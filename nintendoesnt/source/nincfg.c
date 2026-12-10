#include "nincfg.h"
#include "covers.h"
#include "sound.h"

#include <gccore.h>
#include <wiiuse/wpad.h>
#include <ogc/audio.h>
#include <ogc/cache.h>
#include <ogc/irq.h>
#include <ogc/system.h>
#include <sys/stat.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Verify exact official fix94/nintendont NIN_CFG binary struct size (548 bytes)
_Static_assert(sizeof(NIN_CFG) == 548, "NIN_CFG must match official fix94/nintendont 548-byte layout!");

void nincfg_init_defaults(NIN_CFG *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->Magicbytes    = NIN_CFG_MAGIC;
    cfg->Version       = NIN_CFG_VERSION;
    cfg->Config        = NIN_CFG_MEMCARDEMU | NIN_CFG_CC_RUMBLE;
    cfg->VideoMode     = NIN_VID_AUTO;
    cfg->Language      = NIN_LAN_AUTO;
    cfg->MaxPads       = NIN_CFG_MAXPAD;
    cfg->MemCardBlocks = 2; // 251 blocks (Nintendont recommended!)
}

bool nincfg_load(NIN_CFG *cfg, bool from_usb) {
    nincfg_init_defaults(cfg);
    const char *paths[2] = {
        from_usb ? "usb:/nincfg.bin" : "sd:/nincfg.bin",
        from_usb ? "sd:/nincfg.bin"  : "usb:/nincfg.bin"
    };
    for (int i = 0; i < 2; i++) {
        FILE *f = fopen(paths[i], "rb");
        if (!f) continue;
        NIN_CFG tmp;
        size_t nr = fread(&tmp, 1, sizeof(tmp), f);
        fclose(f);
        if (nr == sizeof(tmp) && tmp.Magicbytes == NIN_CFG_MAGIC && tmp.Version == NIN_CFG_VERSION) {
            *cfg = tmp;
            cfg->Config &= ~NIN_CFG_AUTO_BOOT; // Never keep stuck autoboot
            if (cfg->MaxPads > NIN_CFG_MAXPAD) cfg->MaxPads = NIN_CFG_MAXPAD;
            return true;
        }
    }
    return false;
}

bool nincfg_save(const NIN_CFG *cfg, bool to_usb) {
    NIN_CFG disk_cfg = *cfg;
    disk_cfg.Magicbytes = NIN_CFG_MAGIC;
    disk_cfg.Version    = NIN_CFG_VERSION;
    disk_cfg.Config    &= ~NIN_CFG_AUTO_BOOT; // Keep manual Nintendont menu usable!

    const char *p = to_usb ? "usb:/nincfg.bin" : "sd:/nincfg.bin";
    FILE *f = fopen(p, "wb");
    if (!f) return false;
    bool ok = (fwrite(&disk_cfg, 1, sizeof(disk_cfg), f) == sizeof(disk_cfg));
    fclose(f);
    return ok;
}

// ---------------------------------------------------------------------------
// Position-Independent MEM2 DOL Chainloader Trampoline
// Runs safely at 0x91F00000 in MEM2 while loading Nintendont DOL into MEM1!
// Zero external libogc calls (all cache ops inline PPC asm).
// ---------------------------------------------------------------------------
typedef struct {
    u32 text_off[7];
    u32 data_off[11];
    u32 text_addr[7];
    u32 data_addr[11];
    u32 text_sz[7];
    u32 data_sz[11];
    u32 bss_addr;
    u32 bss_sz;
    u32 entry;
} DolHeader;

static void __attribute__((noinline, optimize("O1,no-tree-loop-distribute-patterns")))
dol_trampoline_code(const u8 *dol_buf, char *cmdline_buf, int cmdline_len) {
    const DolHeader *hdr = (const DolHeader *)dol_buf;

    // 1. Copy all 7 text sections + flush/invalidate I-cache (volatile prevents memcpy synthesis!)
    for (int i = 0; i < 7; i++) {
        u32 sz = hdr->text_sz[i];
        if (!sz) continue;
        const u8 *src = dol_buf + hdr->text_off[i];
        volatile u8 *dst = (volatile u8 *)hdr->text_addr[i];
        for (u32 k = 0; k < sz; k++) dst[k] = src[k];
        for (u32 addr = hdr->text_addr[i] & ~31u; addr < hdr->text_addr[i] + sz; addr += 32) {
            __asm__ __volatile__("dcbst 0,%0; sync; icbi 0,%0" :: "r"(addr) : "memory");
        }
    }

    // 2. Copy all 11 data sections + flush D-cache
    for (int i = 0; i < 11; i++) {
        u32 sz = hdr->data_sz[i];
        if (!sz) continue;
        const u8 *src = dol_buf + hdr->data_off[i];
        volatile u8 *dst = (volatile u8 *)hdr->data_addr[i];
        for (u32 k = 0; k < sz; k++) dst[k] = src[k];
        for (u32 addr = hdr->data_addr[i] & ~31u; addr < hdr->data_addr[i] + sz; addr += 32) {
            __asm__ __volatile__("dcbst 0,%0" :: "r"(addr) : "memory");
        }
    }

    // 3. Zero BSS + flush (volatile prevents memset synthesis!)
    if (hdr->bss_sz > 0) {
        volatile u8 *bss = (volatile u8 *)hdr->bss_addr;
        for (u32 k = 0; k < hdr->bss_sz; k++) bss[k] = 0;
        for (u32 addr = hdr->bss_addr & ~31u; addr < hdr->bss_addr + hdr->bss_sz; addr += 32) {
            __asm__ __volatile__("dcbst 0,%0" :: "r"(addr) : "memory");
        }
    }

    // 4. Populate official Wii libogc struct __argv at entry + 8 (0x80004008)
    //    (entry + 4 holds the static "_arg" marker; __system_argv points to entry + 8!)
    u32 entry = hdr->entry;
    volatile u32 *marker = (volatile u32 *)(entry + 4);
    if (*marker == 0x5F617267u) {
        volatile u32 *argv_hdr = (volatile u32 *)(entry + 8);
        argv_hdr[0] = 0x5F617267u;       // argvMagic = ARGV_MAGIC ("_arg")
        argv_hdr[1] = (u32)cmdline_buf;  // commandLine
        argv_hdr[2] = (u32)cmdline_len;  // length
        argv_hdr[3] = 0;                 // argc
        argv_hdr[4] = 0;                 // argv
        argv_hdr[5] = 0;                 // endARGV
        u32 a = entry & ~31u;
        __asm__ __volatile__("dcbst 0,%0; dcbst 0,%1" :: "r"(a), "r"(a + 32) : "memory");
    }

    __asm__ __volatile__("sync; isync" ::: "memory");

    // 5. Jump straight to Nintendont entry point!
    void (*ep)(void) = (void (*)(void))entry;
    ep();
    while (1) {}
}

static void dol_trampoline_end(void) {}

/* ---------------------------------------------------------------------------
 * Silent High-Speed Virtual Memory Card Pre-Creator (matches MemCard.c 100%)
 * Pre-creates /saves/<ID4>.raw (or ninmem.raw) in fast 256KB bursts with zero
 * VSync/GRRLIB stalls so Nintendont NEVER shows its blue "Initializing virtual
 * memory card..." screen even on a game's very first boot!
 * --------------------------------------------------------------------------- */
typedef struct __attribute__((packed)) {
    u8  reserved1[12];
    u64 formatTime;
    u32 sramBias;
    u32 sramLang;
    u32 reserved2;
    u16 device_id;
    u16 size;
    u16 encoding;
    u8  reserved3[0x1D6];
    u16 chksum1;
    u16 chksum2;
} GcCardHeader;

static void mc_checksum(const u16 *buf, u32 size, u16 *c1, u16 *c2) {
    u16 s1 = 0, s2 = 0;
    for (u32 i = size / 2; i > 0; i--, buf++) {
        s1 = (u16)(s1 + *buf);
        s2 = (u16)(s2 + (*buf ^ 0xFFFFu));
    }
    if (s1 == 0xFFFFu) s1 = 0;
    if (s2 == 0xFFFFu) s2 = 0;
    *c1 = s1;
    *c2 = s2;
}

static void ensure_memcard_ready(const NIN_CFG *cfg, const GameEntry *game) {
    if (!cfg || !game || game->fmt == FMT_DISC) return;
    if (!(cfg->Config & NIN_CFG_MEMCARDEMU)) return;

    u8 mc_idx = (cfg->MemCardBlocks > 5) ? 2 : cfg->MemCardBlocks;
    u32 total_size = 1u << (mc_idx + 19);
    u16 free_blocks = (u16)((1u << (mc_idx + 6)) - 5u);

    const char *root = (cfg->Config & NIN_CFG_USB) ? "usb:" : "sd:";
    char saves_dir[32], mc_path[64];
    snprintf(saves_dir, sizeof(saves_dir), "%s/saves", root);

    if (cfg->Config & NIN_CFG_MC_MULTI) {
        bool is_jpn = (game->region == 0 || game->region == 4);
        snprintf(mc_path, sizeof(mc_path), "%s/%s.raw", saves_dir, is_jpn ? "ninmemj" : "ninmem");
    } else {
        snprintf(mc_path, sizeof(mc_path), "%s/%.4s.raw", saves_dir, game->id);
    }

    struct stat st;
    if (stat(mc_path, &st) == 0 && st.st_size >= (off_t)0x80000) {
        return; /* Already exists -> 0 ms! */
    }

    mkdir(saves_dir, 0777);
    FILE *f = fopen(mc_path, "wb");
    if (!f) return;

    u8 *base = (u8 *)memalign(32, 0x10000);
    if (!base) { fclose(f); return; }

    memset(base, 0xFF, 0x6000);
    memset(base + 0x6000, 0x00, 0x4000);
    memset(base + 0xA000, 0x00, 0x6000);

    GcCardHeader *hdr = (GcCardHeader *)base;
    memset(hdr->reserved1, 0, sizeof(hdr->reserved1));
    hdr->formatTime = 0;
    hdr->sramBias   = 0x17CA2A85u;
    hdr->sramLang   = cfg->Language;
    hdr->device_id  = 0;
    hdr->size       = (u16)(total_size >> 17);
    if (game->region == 0 || game->region == 4) {
        hdr->reserved2 = 2;
        hdr->encoding  = 1;
    } else {
        hdr->reserved2 = 0;
        hdr->encoding  = 0;
    }
    mc_checksum((const u16 *)hdr, 0x1FC, &hdr->chksum1, &hdr->chksum2);

    *((u16 *)(base + 0x3FFA)) = 0;
    *((u16 *)(base + 0x5FFA)) = 1;
    mc_checksum((const u16 *)(base + 0x2000), 0x1FFC, (u16 *)(base + 0x3FFC), (u16 *)(base + 0x3FFE));
    mc_checksum((const u16 *)(base + 0x4000), 0x1FFC, (u16 *)(base + 0x5FFC), (u16 *)(base + 0x5FFE));

    *((u16 *)(base + 0x6004)) = 0;
    *((u16 *)(base + 0x8004)) = 1;
    *((u16 *)(base + 0x6006)) = free_blocks;
    *((u16 *)(base + 0x8006)) = free_blocks;
    *((u16 *)(base + 0x6008)) = 4;
    *((u16 *)(base + 0x8008)) = 4;
    mc_checksum((const u16 *)(base + 0x6004), 0x1FFC, (u16 *)(base + 0x6000), (u16 *)(base + 0x6002));
    mc_checksum((const u16 *)(base + 0x8004), 0x1FFC, (u16 *)(base + 0x8000), (u16 *)(base + 0x8002));

    /* Write formatted first 64KB block */
    fwrite(base, 1, 0x10000, f);

    /* Fast-fill remaining blocks in 256KB zero-cleared bursts (zero VSync stalls!) */
    u32 rem = total_size - 0x10000;
    u8 *zbuf = (u8 *)memalign(32, 0x40000);
    if (zbuf) {
        memset(zbuf, 0, 0x40000);
        while (rem > 0) {
            u32 chunk = (rem > 0x40000) ? 0x40000 : rem;
            fwrite(zbuf, 1, chunk, f);
            rem -= chunk;
        }
        free(zbuf);
    } else {
        memset(base, 0, 0x10000);
        while (rem > 0) {
            u32 chunk = (rem > 0x10000) ? 0x10000 : rem;
            fwrite(base, 1, chunk, f);
            rem -= chunk;
        }
    }

    fclose(f);
    free(base);
}

/* Configure 0x80001800 exit stub (used by Nintendont's R+Z+B+D-Down shortcut) */
static void configure_exit_stub(int exit_target) {
    if (exit_target == 1) {
        /* SYS MENU / PRIILOADER: clear STUBHAXX so Nintendont's resetstub launches
           System Menu (00000001-00000002), which Priiloader redirects straight back
           into Nintendoesn't when installed as Priiloader's Return-To file! */
        memset((void *)0x80001800, 0, 0x1800);
        DCFlushRange((void *)0x80001800, 0x1800);
        return;
    }
    if (exit_target == 2) {
        /* FORWARDER CHANNEL (NDNT = 0x000100014E444E54): verify installed on NAND,
           then patch the reload stub's HBC channel ID (LULZ / OHBC / JODI / HBC0) -> NDNT */
        u32 views = 0;
        u64 ndnt_tid = 0x000100014E444E54ULL;
        if (ES_GetNumTicketViews(ndnt_tid, &views) < 0 || views == 0) {
            return; /* Channel not installed - safely keep current HBC stub */
        }
        u8 *stub = (u8 *)0x80001800;
        static const u8 HBC_IDS[4][4] = {
            {'L','U','L','Z'}, {'O','H','B','C'}, {'J','O','D','I'}, {'H','B','C','0'}
        };
        for (int off = 0; off <= 0x17FC; off += 4) {
            for (int k = 0; k < 4; k++) {
                if (memcmp(stub + off, HBC_IDS[k], 4) == 0) {
                    stub[off + 0] = 'N'; stub[off + 1] = 'D';
                    stub[off + 2] = 'N'; stub[off + 3] = 'T';
                }
            }
        }
        DCFlushRange((void *)0x80001800, 0x1800);
        ICInvalidateRange((void *)0x80001800, 0x1800);
    }
}

bool nincfg_launch_nintendont(const NIN_CFG *launch_cfg_in, const GameEntry *game,
                              const char *disc_path_override, int exit_target,
                              bool classic_menu_only, GameLibrary *lib,
                              char *err_out, int err_sz) {
    static const char *DOL_PATHS[] = {
        "sd:/apps/nintendoesnt/nintendont.dol",
        "sd:/apps/nintendont/boot.dol",
        "usb:/apps/nintendoesnt/nintendont.dol",
        "usb:/apps/nintendont/boot.dol",
        "sd:/apps/nintendont_cf/nintendont.dol",
        "usb:/apps/nintendont_cf/nintendont.dol"
    };

    const char *found_path = NULL;
    FILE *fp = NULL;
    for (int i = 0; i < (int)(sizeof(DOL_PATHS) / sizeof(DOL_PATHS[0])); i++) {
        fp = fopen(DOL_PATHS[i], "rb");
        if (fp) {
            found_path = DOL_PATHS[i];
            break;
        }
    }
    if (!fp) {
        snprintf(err_out, err_sz, "nintendont.dol not found in /apps/nintendoesnt/ or /apps/nintendont/");
        return false;
    }

    fseek(fp, 0, SEEK_END);
    long dol_sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (dol_sz < 0x100 || dol_sz > 4 * 1024 * 1024) {
        fclose(fp);
        snprintf(err_out, err_sz, "Invalid nintendont.dol size (%ld)", dol_sz);
        return false;
    }

    // Load official Nintendont DOL straight into safe MEM2 buffer (0x91800000)
    u8 *mem2_dol = (u8 *)0x91800000;
    size_t nr = fread(mem2_dol, 1, (size_t)dol_sz, fp);
    fclose(fp);
    if ((long)nr != dol_sz) {
        snprintf(err_out, err_sz, "Failed reading nintendont.dol");
        return false;
    }
    DCFlushRange(mem2_dol, (u32)dol_sz);

    // Prepare exact NIN_CFG for autoboot (includes any per-game overrides)
    NIN_CFG launch_cfg = *launch_cfg_in;
    launch_cfg.Magicbytes = NIN_CFG_MAGIC;
    launch_cfg.Version    = NIN_CFG_VERSION;
    if (launch_cfg.MaxPads > NIN_CFG_MAXPAD) launch_cfg.MaxPads = NIN_CFG_MAXPAD;

    if (game && !classic_menu_only) {
        if (game->is_usb) launch_cfg.Config |= NIN_CFG_USB;
        else              launch_cfg.Config &= ~NIN_CFG_USB;

        const char *chosen_path = (disc_path_override && disc_path_override[0])
                                    ? disc_path_override : game->nin_path;
        memset(launch_cfg.GamePath, 0, sizeof(launch_cfg.GamePath));
        snprintf(launch_cfg.GamePath, sizeof(launch_cfg.GamePath), "%.254s", chosen_path);
        memcpy(&launch_cfg.GameID, game->id, 4);

        launch_cfg.Config |= NIN_CFG_AUTO_BOOT;

        /* Pre-create virtual memory card silently & rapidly so Nintendont skips its blue screen! */
        ensure_memcard_ready(&launch_cfg, game);
        configure_exit_stub(exit_target);
    } else {
        nincfg_save(&launch_cfg, (launch_cfg.Config & NIN_CFG_USB) != 0);
        launch_cfg.Config &= ~NIN_CFG_AUTO_BOOT;
    }

    // Build __argv commandLine buffer in safe MEM2 (0x91700000)
    // argv[0] = dol path string + NUL, argv[1] = raw 548-byte NIN_CFG struct + trailing NUL!
    char *mem2_cmd = (char *)0x91700000;
    int p0_len = (int)strlen(found_path) + 1;
    memcpy(mem2_cmd, found_path, (size_t)p0_len);
    int total_cmd_len = p0_len;
    if (!classic_menu_only && game) {
        memcpy(mem2_cmd + p0_len, &launch_cfg, sizeof(NIN_CFG));
        total_cmd_len += (int)sizeof(NIN_CFG);
    }
    mem2_cmd[total_cmd_len++] = '\0';
    DCFlushRange(mem2_cmd, (u32)total_cmd_len + 32);

    // Cleanly shut down CoverFlow worker threads, audio, storage, controllers, and video
    sound_shutdown();
    covers_shutdown();
    games_unmount_storage(lib);
    WPAD_Shutdown();
    AUDIO_StopDMA();
    VIDEO_SetBlack(TRUE);
    VIDEO_Flush();
    VIDEO_WaitVSync();

    // Copy position-independent DOL trampoline into safe MEM2 (0x91F00000)
    u32 tramp_sz = (u32)((uintptr_t)dol_trampoline_end - (uintptr_t)dol_trampoline_code);
    if (tramp_sz < 512 || tramp_sz > 8192) tramp_sz = 2048;
    void *mem2_tramp = (void *)0x91F00000;
    memcpy(mem2_tramp, (const void *)dol_trampoline_code, tramp_sz);
    DCFlushRange(mem2_tramp, tramp_sz);
    ICInvalidateRange(mem2_tramp, tramp_sz);

    // Stop IOS/GX/VI/interrupts cleanly via libogc SYS_SHUTDOWN, then jump to MEM2 trampoline!
    SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
    IRQ_Disable();

    void (*jump_fn)(const u8 *, char *, int) = (void (*)(const u8 *, char *, int))mem2_tramp;
    jump_fn(mem2_dol, mem2_cmd, total_cmd_len);

    return true;
}
