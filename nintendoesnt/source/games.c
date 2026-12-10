#include "games.h"
#include "profiles.h"

#include <fat.h>
#include <sdcard/wiisd_io.h>
#include <ogc/usbstorage.h>
#include <dirent.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

void games_mount_storage(GameLibrary *lib) {
    lib->sd_mounted  = fatMountSimple("sd",  &__io_wiisd);
    lib->usb_mounted = fatMountSimple("usb", &__io_usbstorage);
}

void games_unmount_storage(GameLibrary *lib) {
    if (lib->sd_mounted)  { fatUnmount("sd:");  lib->sd_mounted = false; }
    if (lib->usb_mounted) { fatUnmount("usb:"); lib->usb_mounted = false; }
}

static u32 be32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}

static bool has_ext(const char *name, const char *ext) {
    size_t nl = strlen(name), el = strlen(ext);
    return (nl > el && strcasecmp(name + nl - el, ext) == 0);
}

static void clean_gc_title(const u8 *raw64, char *out, int out_sz) {
    int o = 0;
    for (int i = 0; i < 64 && raw64[i] != 0 && o < out_sz - 1; i++) {
        u8 c = raw64[i];
        if (c >= 32 && c <= 126) out[o++] = (char)c;
        else if (c == '\t' || c == '\r' || c == '\n') out[o++] = ' ';
    }
    while (o > 0 && out[o - 1] == ' ') o--;
    out[o] = '\0';
}

static bool probe_gc_file(const char *full_path, const char *nin_path, u8 disc_num,
                          bool is_usb, GameEntry *out) {
    FILE *f = fopen(full_path, "rb");
    if (!f) return false;

    u8 hdr[0x100];
    if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr)) {
        fclose(f);
        return false;
    }

    DiscFormat fmt = FMT_FULL;
    long bi2_off = 0x458;

    static const u8 CISO_MAGIC[8] = {'C','I','S','O',0x00,0x00,0x20,0x00};
    if (memcmp(hdr, CISO_MAGIC, 8) == 0 && be32(hdr + 0x1C) != 0xC2339F3Du) {
        if (fseek(f, 0x8000, SEEK_SET) != 0 || fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr)) {
            fclose(f);
            return false;
        }
        fmt = FMT_CISO;
        bi2_off = 0x8458;
    } else {
        struct stat st;
        if (stat(full_path, &st) == 0 && st.st_size < 1459978240LL) {
            fmt = FMT_SHRUNK;
        }
    }

    if (be32(hdr + 0x1C) != 0xC2339F3Du) {
        fclose(f);
        return false;
    }

    u8 bi2_buf[4] = {0, 1, 0, 0};
    if (fseek(f, bi2_off, SEEK_SET) == 0) {
        (void)fread(bi2_buf, 1, 4, f);
    }
    fclose(f);

    memset(out, 0, sizeof(*out));
    for (int i = 0; i < 6; i++) {
        char c = (char)hdr[i];
        out->id[i] = isprint((unsigned char)c) ? c : '0';
    }
    out->id[6] = '\0';

    clean_gc_title(hdr + 0x20, out->name, sizeof(out->name));
    if (out->name[0] == '\0') {
        snprintf(out->name, sizeof(out->name), "GameCube Title [%.6s]", out->id);
    }
    snprintf(out->nin_path, sizeof(out->nin_path), "%s", nin_path);
    /* Also read disc index from GC header offset 0x06 if filename didn't flag it */
    if (disc_num == 0 && hdr[6] == 1) disc_num = 1;
    out->disc_num = disc_num;
    out->region   = (u8)(be32(bi2_buf) & 0x07);
    out->fmt      = fmt;
    out->is_usb   = is_usb;
    return true;
}

static bool probe_gc_fst(const char *dir_full, const char *nin_dir, bool is_usb, GameEntry *out) {
    char boot_path[384];
    snprintf(boot_path, sizeof(boot_path), "%s/sys/boot.bin", dir_full);
    FILE *f = fopen(boot_path, "rb");
    if (!f) return false;

    u8 hdr[0x100];
    if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr)) {
        fclose(f);
        return false;
    }
    fclose(f);

    if (be32(hdr + 0x1C) != 0xC2339F3Du) return false;

    memset(out, 0, sizeof(*out));
    for (int i = 0; i < 6; i++) {
        char c = (char)hdr[i];
        out->id[i] = isprint((unsigned char)c) ? c : '0';
    }
    out->id[6] = '\0';
    clean_gc_title(hdr + 0x20, out->name, sizeof(out->name));
    if (out->name[0] == '\0') snprintf(out->name, sizeof(out->name), "FST Title [%.6s]", out->id);
    snprintf(out->nin_path, sizeof(out->nin_path), "%.253s/", nin_dir);
    out->disc_num = 0;
    out->region   = (out->id[3] == 'J') ? 0 : ((out->id[3] == 'P') ? 2 : 1);
    out->fmt      = FMT_FST;
    out->is_usb   = is_usb;
    return true;
}

static int cmp_games(const void *a, const void *b) {
    const GameEntry *ga = (const GameEntry *)a;
    const GameEntry *gb = (const GameEntry *)b;
    if (ga->fmt == FMT_DISC && gb->fmt != FMT_DISC) return 1;
    if (gb->fmt == FMT_DISC && ga->fmt != FMT_DISC) return -1;
    int r = strcasecmp(ga->name, gb->name);
    if (r != 0) return r;
    return (int)ga->disc_num - (int)gb->disc_num;
}

/* Collapse 2-disc games with matching 6-char Game ID into one clean shelf cover! */
static void group_multi_disc_games(GameLibrary *lib) {
    int out_n = 0;
    for (int i = 0; i < lib->count; i++) {
        GameEntry *cur = &lib->items[i];
        if (cur->fmt == FMT_DISC) {
            lib->items[out_n++] = *cur;
            continue;
        }
        int match = -1;
        for (int j = 0; j < out_n; j++) {
            if (lib->items[j].fmt != FMT_DISC &&
                strcmp(lib->items[j].id, cur->id) == 0 &&
                !lib->items[j].has_disc2) {
                match = j;
                break;
            }
        }
        if (match >= 0) {
            GameEntry *dst = &lib->items[match];
            if (cur->disc_num == 0 && dst->disc_num != 0) {
                /* Swap so Disc 1 is always primary and Disc 2 is secondary */
                char tmp[256];
                snprintf(tmp, sizeof(tmp), "%s", dst->nin_path);
                snprintf(dst->nin_path, sizeof(dst->nin_path), "%s", cur->nin_path);
                snprintf(dst->nin_path_disc2, sizeof(dst->nin_path_disc2), "%s", tmp);
                dst->disc_num = 0;
            } else {
                snprintf(dst->nin_path_disc2, sizeof(dst->nin_path_disc2), "%s", cur->nin_path);
            }
            dst->has_disc2 = true;
        } else {
            lib->items[out_n++] = *cur;
        }
    }
    lib->count = out_n;
}

static void check_ipl_bios(GameLibrary *lib) {
    static const char *IPL_PATHS[] = {
        "sd:/iplusa.bin", "sd:/ipl.bin", "sd:/iplpal.bin", "sd:/ipljap.bin",
        "usb:/iplusa.bin", "usb:/ipl.bin", "usb:/iplpal.bin", "usb:/ipljap.bin"
    };
    lib->has_ipl_bios = false;
    lib->ipl_path[0] = '\0';
    for (int i = 0; i < (int)(sizeof(IPL_PATHS) / sizeof(IPL_PATHS[0])); i++) {
        struct stat st;
        if (stat(IPL_PATHS[i], &st) == 0 && st.st_size >= 512 * 1024) {
            lib->has_ipl_bios = true;
            snprintf(lib->ipl_path, sizeof(lib->ipl_path), "%s", IPL_PATHS[i]);
            return;
        }
    }
}

void games_refresh_badges(GameLibrary *lib) {
    if (!lib) return;
    check_ipl_bios(lib);
    for (int i = 0; i < lib->count; i++) {
        GameEntry *g = &lib->items[i];
        if (g->fmt == FMT_DISC) continue;

        /* 1. Memory card save check (/saves/<ID4>.raw) */
        g->has_save = false;
        g->save_kb = 0;
        const char *roots[2] = { g->is_usb ? "usb:" : "sd:", g->is_usb ? "sd:" : "usb:" };
        for (int r = 0; r < 2; r++) {
            char spath[96];
            snprintf(spath, sizeof(spath), "%s/saves/%.4s.raw", roots[r], g->id);
            struct stat st;
            if (stat(spath, &st) == 0 && st.st_size > 0) {
                g->has_save = true;
                g->save_kb = (u32)((st.st_size + 1023) / 1024);
                break;
            }
        }

        /* 2. Ocarina / Gecko cheat file check (/codes/<ID6>.gct) */
        g->has_cheat = profiles_find_gct(g, NULL, 0);

        /* 3. Per-game profile existence check */
        g->has_profile = profiles_exists(g->id);

        /* 4. Native Broadband Adapter (BBA) LAN / Online title detection */
        if (strncmp(g->id, "GM4", 3) == 0 ||  /* Mario Kart: Double Dash!! */
            strncmp(g->id, "GKY", 3) == 0 ||  /* Kirby Air Ride */
            strncmp(g->id, "GTE", 3) == 0) {  /* 1080 Avalanche */
            g->bba_mode = 1;
        } else if (strncmp(g->id, "GPO", 3) == 0 || /* PSO Ep 1&2 / Plus */
                   strncmp(g->id, "GPS", 3) == 0 || /* PSO Ep III */
                   strncmp(g->id, "GHE", 3) == 0) { /* Homeland */
            g->bba_mode = 2;
        } else {
            g->bba_mode = 0;
        }
    }
    /* Apply Favorites & Play History from library.ini */
    profiles_apply_library_meta(lib);
}

int games_scan(GameLibrary *lib, StorageDev dev) {
    lib->active_dev = dev;
    lib->count = 0;

    bool is_usb = (dev == DEV_USB);
    const char *root = is_usb ? "usb:" : "sd:";

    char games_dir[64];
    snprintf(games_dir, sizeof(games_dir), "%s/games", root);

    DIR *dir = opendir(games_dir);
    if (dir) {
        struct dirent *ent;
        while ((ent = readdir(dir)) != NULL && lib->count < MAX_GAMES - 1) {
            const char *dn = ent->d_name;
            if (dn[0] == '.') continue;

            char full[320];
            snprintf(full, sizeof(full), "%s/%s", games_dir, dn);

            struct stat st;
            if (stat(full, &st) != 0) continue;

            if (S_ISDIR(st.st_mode)) {
                static const char *SUB_FILES[8] = {
                    "game.ciso", "game.cso", "game.gcm", "game.iso",
                    "disc2.ciso", "disc2.cso", "disc2.gcm", "disc2.iso"
                };
                bool found_any = false;
                for (int i = 0; i < 8 && lib->count < MAX_GAMES - 1; i++) {
                    char fpath[384], npath[256];
                    snprintf(fpath, sizeof(fpath), "%s/%s", full, SUB_FILES[i]);
                    snprintf(npath, sizeof(npath), "/games/%s/%s", dn, SUB_FILES[i]);
                    GameEntry ge;
                    if (probe_gc_file(fpath, npath, (i >= 4) ? 1 : 0, is_usb, &ge)) {
                        lib->items[lib->count++] = ge;
                        found_any = true;
                        if (i < 4) i = 3;
                        else break;
                    }
                }
                if (!found_any && lib->count < MAX_GAMES - 1) {
                    char ndir[256];
                    snprintf(ndir, sizeof(ndir), "/games/%s", dn);
                    GameEntry ge;
                    if (probe_gc_fst(full, ndir, is_usb, &ge)) {
                        lib->items[lib->count++] = ge;
                    }
                }
            } else {
                if (has_ext(dn, ".iso") || has_ext(dn, ".gcm") ||
                    has_ext(dn, ".ciso") || has_ext(dn, ".cso")) {
                    char npath[256];
                    snprintf(npath, sizeof(npath), "/games/%s", dn);
                    GameEntry ge;
                    if (probe_gc_file(full, npath, 0, is_usb, &ge)) {
                        lib->items[lib->count++] = ge;
                    }
                }
            }
        }
        closedir(dir);
    }

    // Group 2-disc games cleanly into a single shelf cover before adding Optical Disc entry
    group_multi_disc_games(lib);

    if (lib->count < MAX_GAMES) {
        GameEntry *disc = &lib->items[lib->count++];
        memset(disc, 0, sizeof(*disc));
        snprintf(disc->id, sizeof(disc->id), "DISC01");
        snprintf(disc->name, sizeof(disc->name), "Boot GameCube Disc in Drive");
        snprintf(disc->nin_path, sizeof(disc->nin_path), "di");
        disc->region = 1;
        disc->fmt = FMT_DISC;
        disc->is_usb = is_usb;
    }

    if (lib->count > 1) {
        qsort(lib->items, (size_t)lib->count, sizeof(GameEntry), cmp_games);
    }

    games_refresh_badges(lib);
    return lib->count;
}

const char *games_region_str(u8 region) {
    switch (region) {
        case 0: return "JPN";
        case 1: return "USA";
        case 2: return "PAL";
        case 4: return "KOR";
        default: return "NTSC";
    }
}

const char *games_format_str(DiscFormat fmt) {
    switch (fmt) {
        case FMT_FULL:   return "1:1 ISO";
        case FMT_SHRUNK: return "SHRUNK";
        case FMT_CISO:   return "CISO";
        case FMT_FST:    return "FST";
        case FMT_DISC:   return "OPTICAL DISC";
        default:         return "ISO";
    }
}

const char *games_gametdb_region(const char *id6) {
    if (!id6 || strlen(id6) < 4) return "US";
    switch (id6[3]) {
        case 'E': return "US";
        case 'J': return "JA";
        case 'P': return "EN";
        case 'D': return "DE";
        case 'F': return "FR";
        case 'S': return "ES";
        case 'I': return "IT";
        case 'K': return "KO";
        default:  return "US";
    }
}

char games_first_letter(const char *name) {
    if (!name || !name[0]) return '#';
    unsigned char c = (unsigned char)name[0];
    if (isalpha(c)) return (char)toupper(c);
    return '#';
}
