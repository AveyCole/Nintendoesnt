#include "profiles.h"

#include <dirent.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define BASE_DIR     "sd:/apps/nintendoesnt"
#define PROF_DIR     "sd:/apps/nintendoesnt/profiles"
#define LIB_META_INI "sd:/apps/nintendoesnt/library.ini"
#define PREFS_INI    "sd:/apps/nintendoesnt/prefs.ini"
#define BACKUP_DIR   "sd:/saves_backup"

static u32 s_play_seq_counter = 1;

static void ensure_dirs(void) {
    mkdir("sd:/apps", 0777);
    mkdir(BASE_DIR, 0777);
    mkdir(PROF_DIR, 0777);
}

static void trim_crlf(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ')) s[--n] = '\0';
}

void profiles_defaults(GameProfile *p) {
    p->video_mode    = VOVR_GLOBAL;
    p->deflicker     = OVR_GLOBAL;
    p->widescreen    = OVR_GLOBAL;
    p->skip_ipl      = OVR_GLOBAL;
    p->native_si     = OVR_GLOBAL;
    p->memcard_emu   = OVR_GLOBAL;
    p->memcard_multi = OVR_GLOBAL;
    p->cheats        = OVR_GLOBAL;
    p->rem_limit     = OVR_GLOBAL;
    p->video_scale   = -1;
    p->bba_emu       = OVR_GLOBAL;
    p->bba_profile   = -1;
}

bool profiles_is_default(const GameProfile *p) {
    return (p->video_mode == VOVR_GLOBAL &&
            p->deflicker == OVR_GLOBAL &&
            p->widescreen == OVR_GLOBAL &&
            p->skip_ipl == OVR_GLOBAL &&
            p->native_si == OVR_GLOBAL &&
            p->memcard_emu == OVR_GLOBAL &&
            p->memcard_multi == OVR_GLOBAL &&
            p->cheats == OVR_GLOBAL &&
            p->rem_limit == OVR_GLOBAL &&
            p->video_scale == -1 &&
            p->bba_emu == OVR_GLOBAL &&
            p->bba_profile == -1);
}

bool profiles_exists(const char *id6) {
    char path[128];
    snprintf(path, sizeof(path), "%s/%.6s.ini", PROF_DIR, id6);
    struct stat st;
    return (stat(path, &st) == 0 && st.st_size > 0);
}

bool profiles_load(const char *id6, GameProfile *p) {
    profiles_defaults(p);
    char path[128];
    snprintf(path, sizeof(path), "%s/%.6s.ini", PROF_DIR, id6);
    FILE *f = fopen(path, "r");
    if (!f) return false;

    char line[128];
    while (fgets(line, sizeof(line), f)) {
        trim_crlf(line);
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = line;
        int v = atoi(eq + 1);
        if      (strcmp(k, "video_mode") == 0)    p->video_mode = v;
        else if (strcmp(k, "deflicker") == 0)     p->deflicker = v;
        else if (strcmp(k, "widescreen") == 0)    p->widescreen = v;
        else if (strcmp(k, "skip_ipl") == 0)      p->skip_ipl = v;
        else if (strcmp(k, "native_si") == 0)     p->native_si = v;
        else if (strcmp(k, "memcard_emu") == 0)   p->memcard_emu = v;
        else if (strcmp(k, "memcard_multi") == 0) p->memcard_multi = v;
        else if (strcmp(k, "cheats") == 0)        p->cheats = v;
        else if (strcmp(k, "rem_limit") == 0)     p->rem_limit = v;
        else if (strcmp(k, "video_scale") == 0)   p->video_scale = v;
        else if (strcmp(k, "bba_emu") == 0)       p->bba_emu = v;
        else if (strcmp(k, "bba_profile") == 0)   p->bba_profile = v;
    }
    fclose(f);
    return true;
}

bool profiles_save(const char *id6, const GameProfile *p) {
    if (profiles_is_default(p)) {
        profiles_delete(id6);
        return true;
    }
    ensure_dirs();
    char path[128];
    snprintf(path, sizeof(path), "%s/%.6s.ini", PROF_DIR, id6);
    FILE *f = fopen(path, "w");
    if (!f) return false;

    fprintf(f, "video_mode=%d\n", p->video_mode);
    fprintf(f, "deflicker=%d\n", p->deflicker);
    fprintf(f, "widescreen=%d\n", p->widescreen);
    fprintf(f, "skip_ipl=%d\n", p->skip_ipl);
    fprintf(f, "native_si=%d\n", p->native_si);
    fprintf(f, "memcard_emu=%d\n", p->memcard_emu);
    fprintf(f, "memcard_multi=%d\n", p->memcard_multi);
    fprintf(f, "cheats=%d\n", p->cheats);
    fprintf(f, "rem_limit=%d\n", p->rem_limit);
    fprintf(f, "video_scale=%d\n", p->video_scale);
    fprintf(f, "bba_emu=%d\n", p->bba_emu);
    fprintf(f, "bba_profile=%d\n", p->bba_profile);
    fclose(f);
    return true;
}

void profiles_delete(const char *id6) {
    char path[128];
    snprintf(path, sizeof(path), "%s/%.6s.ini", PROF_DIR, id6);
    remove(path);
}

static void apply_bit(unsigned int *cfg, unsigned int mask, int tri) {
    if (tri == OVR_ON)       *cfg |= mask;
    else if (tri == OVR_OFF) *cfg &= ~mask;
}

void profiles_apply_to_nincfg(const NIN_CFG *global_cfg, const GameProfile *prof,
                              const GameEntry *game, NIN_CFG *out_cfg) {
    *out_cfg = *global_cfg;
    if (!prof) return;

    if (prof->video_mode != VOVR_GLOBAL) {
        /* Preserve Force Deflicker bit if not explicitly overridden */
        unsigned int df_bit = out_cfg->VideoMode & NIN_VID_FORCE_DF;
        out_cfg->Config &= ~NIN_CFG_FORCE_PROG;
        switch (prof->video_mode) {
            case VOVR_AUTO:
                out_cfg->VideoMode = NIN_VID_AUTO | df_bit;
                break;
            case VOVR_FORCE_NTSC:
                out_cfg->VideoMode = NIN_VID_FORCE | NIN_VID_FORCE_NTSC | df_bit;
                break;
            case VOVR_FORCE_PAL60:
                out_cfg->VideoMode = NIN_VID_FORCE | NIN_VID_FORCE_PAL60 | df_bit;
                break;
            case VOVR_FORCE_480P:
                out_cfg->VideoMode = NIN_VID_FORCE | NIN_VID_FORCE_NTSC | NIN_VID_PROG | df_bit;
                out_cfg->Config |= NIN_CFG_FORCE_PROG;
                break;
        }
    }

    if (prof->deflicker == OVR_ON)       out_cfg->VideoMode |= NIN_VID_FORCE_DF;
    else if (prof->deflicker == OVR_OFF) out_cfg->VideoMode &= ~NIN_VID_FORCE_DF;

    apply_bit(&out_cfg->Config, NIN_CFG_FORCE_WIDE, prof->widescreen);
    apply_bit(&out_cfg->Config, NIN_CFG_SKIP_IPL,   prof->skip_ipl);
    apply_bit(&out_cfg->Config, NIN_CFG_NATIVE_SI,  prof->native_si);
    apply_bit(&out_cfg->Config, NIN_CFG_MEMCARDEMU, prof->memcard_emu);
    apply_bit(&out_cfg->Config, NIN_CFG_MC_MULTI,   prof->memcard_multi);
    apply_bit(&out_cfg->Config, NIN_CFG_CHEATS,     prof->cheats);
    apply_bit(&out_cfg->Config, NIN_CFG_REMLIMIT,   prof->rem_limit);
    apply_bit(&out_cfg->Config, NIN_CFG_BBA_EMU,    prof->bba_emu);

    if (prof->video_scale >= 0) {
        out_cfg->VideoScale = (signed char)prof->video_scale;
    }
    if (prof->bba_profile >= 0 && prof->bba_profile <= 2) {
        out_cfg->NetworkProfile = (unsigned char)prof->bba_profile;
    }

    /* Auto-populate CheatPath when Ocarina cheats are enabled and a .gct file exists */
    if ((out_cfg->Config & NIN_CFG_CHEATS) && game) {
        char cpath[255] = {0};
        if (profiles_find_gct(game, cpath, sizeof(cpath))) {
            out_cfg->Config |= NIN_CFG_CHEAT_PATH;
            snprintf(out_cfg->CheatPath, sizeof(out_cfg->CheatPath), "%s", cpath);
        }
    }
}

void prefs_defaults(AppPrefs *pr) {
    pr->sfx_enabled      = true;
    pr->ambient_bgm      = true;
    pr->ir_enabled       = true;
    pr->crt_sharp_preset = false;
    pr->exit_target      = EXIT_HBC;
    pr->view_mode        = 0; /* Default: GameCube IPL Orbiting Ring */
    snprintf(pr->nickname, sizeof(pr->nickname), "WIIPLAYER");
    snprintf(pr->relay_host, sizeof(pr->relay_host), "192.168.1.100");
    pr->lobby_port       = 44778;
    pr->relay_port       = 44777;
}

void prefs_load(AppPrefs *pr) {
    prefs_defaults(pr);
    FILE *f = fopen(PREFS_INI, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        trim_crlf(line);
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *val = eq + 1;
        int v = atoi(val);
        if      (strcmp(line, "sfx") == 0)     pr->sfx_enabled = (v != 0);
        else if (strcmp(line, "ambient") == 0) pr->ambient_bgm = (v != 0);
        else if (strcmp(line, "ir") == 0)      pr->ir_enabled  = (v != 0);
        else if (strcmp(line, "exit_target") == 0 && v >= 0 && v <= 2) pr->exit_target = v;
        else if (strcmp(line, "view_mode") == 0 && v >= 0 && v <= 1) pr->view_mode = v;
        else if (strcmp(line, "nickname") == 0 && val[0]) snprintf(pr->nickname, sizeof(pr->nickname), "%.15s", val);
        else if (strcmp(line, "relay_host") == 0 && val[0]) snprintf(pr->relay_host, sizeof(pr->relay_host), "%.63s", val);
        else if (strcmp(line, "lobby_port") == 0 && v > 0 && v <= 65535) pr->lobby_port = (u16)v;
        else if (strcmp(line, "relay_port") == 0 && v > 0 && v <= 65535) pr->relay_port = (u16)v;
    }
    fclose(f);
}

void prefs_save(const AppPrefs *pr) {
    ensure_dirs();
    FILE *f = fopen(PREFS_INI, "w");
    if (!f) return;
    fprintf(f, "sfx=%d\n", pr->sfx_enabled ? 1 : 0);
    fprintf(f, "ambient=%d\n", pr->ambient_bgm ? 1 : 0);
    fprintf(f, "ir=%d\n", pr->ir_enabled ? 1 : 0);
    fprintf(f, "exit_target=%d\n", pr->exit_target);
    fprintf(f, "view_mode=%d\n", pr->view_mode);
    fprintf(f, "nickname=%s\n", pr->nickname);
    fprintf(f, "relay_host=%s\n", pr->relay_host);
    fprintf(f, "lobby_port=%u\n", (unsigned)pr->lobby_port);
    fprintf(f, "relay_port=%u\n", (unsigned)pr->relay_port);
    fclose(f);
}

static void save_library_meta(const GameLibrary *lib) {
    ensure_dirs();
    FILE *f = fopen(LIB_META_INI, "w");
    if (!f) return;
    for (int i = 0; i < lib->count; i++) {
        const GameEntry *g = &lib->items[i];
        if (g->fmt == FMT_DISC) continue;
        if (g->is_favorite || g->play_count > 0 || g->last_played_seq > 0) {
            fprintf(f, "%.6s=%d,%u,%u\n", g->id, g->is_favorite ? 1 : 0,
                    (unsigned)g->play_count, (unsigned)g->last_played_seq);
        }
    }
    fclose(f);
}

void profiles_apply_library_meta(GameLibrary *lib) {
    FILE *f = fopen(LIB_META_INI, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        trim_crlf(line);
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        int fav = 0;
        unsigned plays = 0, seq = 0;
        if (sscanf(eq + 1, "%d,%u,%u", &fav, &plays, &seq) >= 1) {
            if (seq >= s_play_seq_counter) s_play_seq_counter = seq + 1;
            for (int i = 0; i < lib->count; i++) {
                if (strcmp(lib->items[i].id, line) == 0) {
                    lib->items[i].is_favorite     = (fav != 0);
                    lib->items[i].play_count      = (u32)plays;
                    lib->items[i].last_played_seq = (u32)seq;
                    break;
                }
            }
        }
    }
    fclose(f);
}

void profiles_toggle_favorite(GameLibrary *lib, int idx) {
    if (!lib || idx < 0 || idx >= lib->count) return;
    if (lib->items[idx].fmt == FMT_DISC) return;
    lib->items[idx].is_favorite = !lib->items[idx].is_favorite;
    save_library_meta(lib);
}

void profiles_record_launch(GameLibrary *lib, int idx) {
    if (!lib || idx < 0 || idx >= lib->count) return;
    if (lib->items[idx].fmt == FMT_DISC) return;
    lib->items[idx].play_count++;
    lib->items[idx].last_played_seq = s_play_seq_counter++;
    save_library_meta(lib);
}

static bool copy_file_chunked(const char *src_path, const char *dst_path) {
    FILE *in = fopen(src_path, "rb");
    if (!in) return false;
    FILE *out = fopen(dst_path, "wb");
    if (!out) { fclose(in); return false; }

    u8 *buf = (u8 *)malloc(32 * 1024);
    if (!buf) { fclose(in); fclose(out); return false; }

    bool ok = true;
    size_t n;
    while ((n = fread(buf, 1, 32 * 1024, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
    }
    free(buf);
    fclose(in);
    fclose(out);
    return ok;
}

bool profiles_backup_save(const GameEntry *g, char *msg_out, int msg_sz) {
    if (!g || g->fmt == FMT_DISC) return false;
    const char *roots[2] = { g->is_usb ? "usb:" : "sd:", g->is_usb ? "sd:" : "usb:" };
    char src[128] = {0};
    for (int r = 0; r < 2; r++) {
        char cand[128];
        snprintf(cand, sizeof(cand), "%s/saves/%.4s.raw", roots[r], g->id);
        struct stat st;
        if (stat(cand, &st) == 0 && st.st_size > 0) {
            snprintf(src, sizeof(src), "%s", cand);
            break;
        }
    }
    if (!src[0]) {
        if (msg_out) snprintf(msg_out, msg_sz, "No save file (/saves/%.4s.raw) yet", g->id);
        return false;
    }

    mkdir(BACKUP_DIR, 0777);
    char dst[128];
    snprintf(dst, sizeof(dst), "%s/%.4s_%.6s.raw", BACKUP_DIR, g->id, g->id);
    if (copy_file_chunked(src, dst)) {
        if (msg_out) snprintf(msg_out, msg_sz, "Backed up %.4s.raw -> /saves_backup/", g->id);
        return true;
    }
    if (msg_out) snprintf(msg_out, msg_sz, "Backup failed writing to SD");
    return false;
}

int profiles_backup_all_saves(bool from_usb, char *msg_out, int msg_sz) {
    char sdir[64];
    snprintf(sdir, sizeof(sdir), "%s/saves", from_usb ? "usb:" : "sd:");
    DIR *d = opendir(sdir);
    if (!d) {
        if (msg_out) snprintf(msg_out, msg_sz, "No %s folder found", sdir);
        return 0;
    }
    mkdir(BACKUP_DIR, 0777);
    int copied = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        size_t nl = strlen(ent->d_name);
        if (nl > 4 && strcasecmp(ent->d_name + nl - 4, ".raw") == 0) {
            char src[160], dst[160];
            snprintf(src, sizeof(src), "%s/%s", sdir, ent->d_name);
            snprintf(dst, sizeof(dst), "%s/%s", BACKUP_DIR, ent->d_name);
            if (copy_file_chunked(src, dst)) copied++;
        }
    }
    closedir(d);
    if (msg_out) snprintf(msg_out, msg_sz, "Backed up %d save(s) -> sd:/saves_backup/", copied);
    return copied;
}

bool profiles_find_gct(const GameEntry *g, char *nin_cheat_path, int path_sz) {
    if (!g || g->fmt == FMT_DISC) return false;
    const char *root = g->is_usb ? "usb:" : "sd:";
    char full[128];
    snprintf(full, sizeof(full), "%s/codes/%.6s.gct", root, g->id);
    struct stat st;
    if (stat(full, &st) == 0 && st.st_size >= 16) {
        if (nin_cheat_path && path_sz > 0) {
            snprintf(nin_cheat_path, path_sz, "/codes/%.6s.gct", g->id);
        }
        return true;
    }
    /* Also check SD /codes/ even if game is on USB */
    if (g->is_usb) {
        snprintf(full, sizeof(full), "sd:/codes/%.6s.gct", g->id);
        if (stat(full, &st) == 0 && st.st_size >= 16) {
            if (nin_cheat_path && path_sz > 0) {
                snprintf(nin_cheat_path, path_sz, "/codes/%.6s.gct", g->id);
            }
            return true;
        }
    }
    return false;
}

bool profiles_has_kenobiwii(void) {
    struct stat st;
    return (stat("sd:/sneek/kenobiwii.bin", &st) == 0 || stat("usb:/sneek/kenobiwii.bin", &st) == 0);
}

const char *tri_label(int v, const char *on_str, const char *off_str) {
    if (v == OVR_ON)  return on_str;
    if (v == OVR_OFF) return off_str;
    return "GLOBAL";
}

const char *vovr_label(int v) {
    switch (v) {
        case VOVR_AUTO:        return "AUTO";
        case VOVR_FORCE_NTSC:  return "FORCE NTSC";
        case VOVR_FORCE_PAL60: return "FORCE PAL60";
        case VOVR_FORCE_480P:  return "FORCE 480p";
        default:               return "GLOBAL";
    }
}
