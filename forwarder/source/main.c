/*
 * Nintendoesn't Wii Home Menu / Priiloader Forwarder DOL
 * ------------------------------------------------------
 * Preserves IOS58 + AHBPROT (never calls IOS_ReloadIOS!) and chainloads
 * sd:/apps/nintendoesnt/boot.dol (or usb:/apps/nintendoesnt/boot.dol)
 * via safe MEM2 trampoline with proper libogc __argv handoff.
 */
#include <gccore.h>
#include <fat.h>
#include <sdcard/wiisd_io.h>
#include <ogc/usbstorage.h>
#include <ogc/cache.h>
#include <ogc/irq.h>
#include <ogc/system.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
fwd_trampoline(const u8 *dol_buf, char *cmdline_buf, int cmdline_len) {
    const DolHeader *hdr = (const DolHeader *)dol_buf;

    for (int i = 0; i < 7; i++) {
        u32 sz = hdr->text_sz[i];
        if (!sz) continue;
        const u8 *src = dol_buf + hdr->text_off[i];
        volatile u8 *dst = (volatile u8 *)hdr->text_addr[i];
        for (u32 k = 0; k < sz; k++) dst[k] = src[k];
        for (u32 a = hdr->text_addr[i] & ~31u; a < hdr->text_addr[i] + sz; a += 32) {
            __asm__ __volatile__("dcbst 0,%0; sync; icbi 0,%0" :: "r"(a) : "memory");
        }
    }

    for (int i = 0; i < 11; i++) {
        u32 sz = hdr->data_sz[i];
        if (!sz) continue;
        const u8 *src = dol_buf + hdr->data_off[i];
        volatile u8 *dst = (volatile u8 *)hdr->data_addr[i];
        for (u32 k = 0; k < sz; k++) dst[k] = src[k];
        for (u32 a = hdr->data_addr[i] & ~31u; a < hdr->data_addr[i] + sz; a += 32) {
            __asm__ __volatile__("dcbst 0,%0; sync; icbi 0,%0" :: "r"(a) : "memory");
        }
    }

    if (hdr->bss_sz > 0) {
        volatile u8 *bss = (volatile u8 *)hdr->bss_addr;
        for (u32 k = 0; k < hdr->bss_sz; k++) bss[k] = 0;
        for (u32 a = hdr->bss_addr & ~31u; a < hdr->bss_addr + hdr->bss_sz; a += 32) {
            __asm__ __volatile__("dcbst 0,%0; sync; icbi 0,%0" :: "r"(a) : "memory");
        }
    }

    u32 entry = hdr->entry;
    volatile u32 *marker = (volatile u32 *)(entry + 4);
    if (*marker == 0x5F617267u) {
        volatile u32 *argv_hdr = (volatile u32 *)(entry + 8);
        argv_hdr[0] = 0x5F617267u;
        argv_hdr[1] = (u32)cmdline_buf;
        argv_hdr[2] = (u32)cmdline_len;
        argv_hdr[3] = 0;
        argv_hdr[4] = 0;
        argv_hdr[5] = 0;
        u32 a = entry & ~31u;
        __asm__ __volatile__("dcbst 0,%0; dcbst 0,%1" :: "r"(a), "r"(a + 32) : "memory");
    }

    __asm__ __volatile__("sync; isync" ::: "memory");
    void (*ep)(void) = (void (*)(void))entry;
    ep();
    while (1) {}
}

static void fwd_trampoline_end(void) {}

static bool try_load_dol(const char *path, u8 *dst, u32 max_sz, u32 *out_sz) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0x100 || (u32)sz > max_sz) {
        fclose(f);
        return false;
    }
    size_t nr = fread(dst, 1, (size_t)sz, f);
    fclose(f);
    if (nr != (size_t)sz) return false;
    *out_sz = (u32)sz;
    return true;
}

int main(void) {
    bool sd_ok  = fatMountSimple("sd",  &__io_wiisd);
    bool usb_ok = fatMountSimple("usb", &__io_usbstorage);

    static const char *PATHS[4] = {
        "sd:/apps/nintendoesnt/boot.dol",
        "usb:/apps/nintendoesnt/boot.dol",
        "sd:/apps/Nintendoesnt/boot.dol",
        "usb:/apps/Nintendoesnt/boot.dol"
    };

    u8 *mem2_dol = (u8 *)0x91800000;
    u32 dol_sz = 0;
    const char *found = NULL;

    for (int i = 0; i < 4; i++) {
        if ((i % 2 == 0 && !sd_ok) || (i % 2 == 1 && !usb_ok)) continue;
        if (try_load_dol(PATHS[i], mem2_dol, 6 * 1024 * 1024, &dol_sz)) {
            found = PATHS[i];
            break;
        }
    }

    if (sd_ok)  fatUnmount("sd:");
    if (usb_ok) fatUnmount("usb:");

    if (found && dol_sz > 0x100) {
        DCFlushRange(mem2_dol, dol_sz);

        char *mem2_cmd = (char *)0x91700000;
        int len = (int)strlen(found) + 1;
        memcpy(mem2_cmd, found, (size_t)len);
        mem2_cmd[len++] = '\0';
        DCFlushRange(mem2_cmd, (u32)len + 32);

        u32 tsz = (u32)((uintptr_t)fwd_trampoline_end - (uintptr_t)fwd_trampoline);
        if (tsz < 512 || tsz > 8192) tsz = 2048;
        void *mem2_tramp = (void *)0x91F00000;
        memcpy(mem2_tramp, (const void *)fwd_trampoline, tsz);
        DCFlushRange(mem2_tramp, tsz);
        ICInvalidateRange(mem2_tramp, tsz);

        SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
        IRQ_Disable();

        void (*jump_fn)(const u8 *, char *, int) = (void (*)(const u8 *, char *, int))mem2_tramp;
        jump_fn(mem2_dol, mem2_cmd, len);
    }

    /* Clean fallback screen if boot.dol is missing from SD/USB */
    VIDEO_Init();
    GXRModeObj *rmode = VIDEO_GetPreferredMode(NULL);
    void *xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(rmode);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();

    printf("\n\n  Nintendoesn't Forwarder Channel (NDNT)\n");
    printf("  --------------------------------------\n");
    printf("  Could not find sd:/apps/nintendoesnt/boot.dol\n");
    printf("  or usb:/apps/nintendoesnt/boot.dol!\n\n");
    printf("  Returning to Wii System Menu in 4 seconds...\n");
    sleep(4);
    SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
    return 0;
}
