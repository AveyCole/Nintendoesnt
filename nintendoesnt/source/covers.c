#include "covers.h"
#include "net_http.h"
#include "stb_image.h"

#include <ogc/lwp.h>
#include <ogc/mutex.h>
#include <ogc/cache.h>
#include <malloc.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Cover flow draws up to 11 cases (center +/- 5). Keep enough slots for the
 * whole prefetch window (center +/- PREFETCH_SPAN) plus headroom so a slot that
 * is on screen never has to be recycled. 32 * 70 KB = ~2.2 MB. */
#define CACHE_SLOTS    32
#define PREFETCH_SPAN  8
#define HOT_FRAMES     8   /* slot drawn within this many frames = GPU may still read it */
#define MISSING_SLOTS  64
#define COVER_SAVE_DIR "sd:/apps/nintendoesnt/covers"
#define FULL_SAVE_DIR  "sd:/apps/nintendoesnt/covers_full"
#define DISC_SAVE_DIR  "sd:/apps/nintendoesnt/covers_disc"

typedef struct {
    char id[8];
    bool valid;
    u32  last_used;
    u8  *buf;
    GXTexObj tex;
} CoverSlot;

static CoverSlot s_slots[CACHE_SLOTS];
static u8 *s_placeholder_buf = NULL;
static GXTexObj s_placeholder_tex;
static u8 *s_disc_buf = NULL;
static GXTexObj s_disc_tex;

/* On-demand 3D Case Inspect textures (Full wrap-around cover + circular mini-disc) */
static u8 *s_full_buf = NULL;
static GXTexObj s_full_tex;
static u8 *s_disc_art_buf = NULL;
static GXTexObj s_disc_art_tex;
static u8 *s_disc_fallback_buf = NULL;
static GXTexObj s_disc_fallback_tex;
static InspectArtStatus s_insp;
static char s_insp_req_id[8] = "";
static volatile bool s_insp_req_pending = false;

static mutex_t s_mtx = LWP_MUTEX_NULL;
static lwp_t s_loader_thread = LWP_THREAD_NULL;
static u8 s_loader_stack[80 * 1024] __attribute__((aligned(32)));
static volatile bool s_stop_loader = false;

static const GameLibrary *s_lib_ref = NULL;
static const int *s_view_ref = NULL;
static volatile int s_view_cnt_ref = 0;
static volatile int s_focus_vidx = 0;

/* IDs with no cover on SD. Kept out of the texture slots so they neither take
 * texture memory nor get re-probed on the SD card every few frames. */
static char s_missing[MISSING_SLOTS][8];
static int  s_missing_next = 0;

static lwp_t s_dl_thread = LWP_THREAD_NULL;
static u8 s_dl_stack[64 * 1024] __attribute__((aligned(32)));
static volatile bool s_stop_dl = false;
static CoverDlStatus s_dl_status;

static void scale_bilinear_rgb565(const u8 *src, int sw, int sh, int dw, int dh, u8 *dst) {
    u16 *out = (u16 *)dst;
    u32 step_x = (u32)(((u64)sw << 16) / dw);
    u32 step_y = (u32)(((u64)sh << 16) / dh);

    for (int ty = 0; ty < dh; ty += 4) {
        for (int tx = 0; tx < dw; tx += 4) {
            for (int dy = 0; dy < 4; dy++) {
                u32 fy = (u32)(ty + dy) * step_y;
                int sy0 = (int)(fy >> 16);
                int sy1 = (sy0 + 1 < sh) ? (sy0 + 1) : (sh - 1);
                u32 wy = (fy >> 8) & 0xFF;
                u32 iwy = 256 - wy;
                const u8 *row0 = src + sy0 * sw * 3;
                const u8 *row1 = src + sy1 * sw * 3;

                for (int dx = 0; dx < 4; dx++) {
                    u32 fx = (u32)(tx + dx) * step_x;
                    int sx0 = (int)(fx >> 16);
                    int sx1 = (sx0 + 1 < sw) ? (sx0 + 1) : (sw - 1);
                    u32 wx = (fx >> 8) & 0xFF;
                    u32 iwx = 256 - wx;

                    const u8 *p00 = row0 + sx0 * 3;
                    const u8 *p10 = row0 + sx1 * 3;
                    const u8 *p01 = row1 + sx0 * 3;
                    const u8 *p11 = row1 + sx1 * 3;

                    u32 r = ((p00[0] * iwx + p10[0] * wx) * iwy + (p01[0] * iwx + p11[0] * wx) * wy) >> 16;
                    u32 g = ((p00[1] * iwx + p10[1] * wx) * iwy + (p01[1] * iwx + p11[1] * wx) * wy) >> 16;
                    u32 b = ((p00[2] * iwx + p10[2] * wx) * iwy + (p01[2] * iwx + p11[2] * wx) * wy) >> 16;

                    *out++ = (u16)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
                }
            }
        }
    }
}

/* Swizzle RGBA32 -> GX_TF_RGB5A3 with circular mini-disc silhouette & spindle hole! */
static void scale_rgba_to_disc_rgb5a3(const u8 *src, int sw, int sh, u8 *dst) {
    u16 *out = (u16 *)dst;
    u32 step_x = (u32)(((u64)sw << 16) / DISC_ART_W);
    u32 step_y = (u32)(((u64)sh << 16) / DISC_ART_H);
    const int cx = DISC_ART_W / 2;
    const int cy = DISC_ART_H / 2;
    const int r_out2 = 77 * 77;
    const int r_in2  = 16 * 16;

    for (int ty = 0; ty < DISC_ART_H; ty += 4) {
        for (int tx = 0; tx < DISC_ART_W; tx += 4) {
            for (int dy = 0; dy < 4; dy++) {
                int py = ty + dy;
                int sy = (int)(((u32)py * step_y) >> 16);
                if (sy >= sh) sy = sh - 1;
                const u8 *row = src + sy * sw * 4;
                for (int dx = 0; dx < 4; dx++) {
                    int px = tx + dx;
                    int sx = (int)(((u32)px * step_x) >> 16);
                    if (sx >= sw) sx = sw - 1;
                    const u8 *p = row + sx * 4;

                    int ddx = px - cx, ddy = py - cy;
                    int d2 = ddx * ddx + ddy * ddy;
                    u8 a = p[3];
                    if (d2 > r_out2 || d2 < r_in2) a = 0;

                    u16 pix;
                    if (a >= 240) {
                        pix = (u16)(0x8000u | ((p[0] >> 3) << 10) | ((p[1] >> 3) << 5) | (p[2] >> 3));
                    } else {
                        pix = (u16)(((a >> 5) << 12) | ((p[0] >> 4) << 8) | ((p[1] >> 4) << 4) | (p[2] >> 4));
                    }
                    *out++ = pix;
                }
            }
        }
    }
}

static void build_placeholder_textures(void) {
    u8 *rgb = (u8 *)malloc(COVER_W * COVER_H * 3);
    if (!rgb) return;

    /* 1. Default GameCube Indigo Box Art placeholder */
    for (int y = 0; y < COVER_H; y++) {
        for (int x = 0; x < COVER_W; x++) {
            u8 r, g, b;
            if (y < 34) {
                r = 18; g = 18; b = 32;
                if (y >= 31) { r = 128; g = 108; b = 235; }
            } else {
                int t = ((y - 34) * 255) / (COVER_H - 34);
                r = (u8)(46 + (t * 20) / 255);
                g = (u8)(34 + (t * 16) / 255);
                b = (u8)(116 + (t * 48) / 255);
                if (x < 4 || x >= COVER_W - 4 || y >= COVER_H - 4) {
                    r = 95; g = 80; b = 185;
                }
            }
            int cx = x - COVER_W / 2;
            int cy = y - 122;
            int adx = cx < 0 ? -cx : cx;
            int ady = cy < 0 ? -cy : cy;
            if (adx < 34 && ady < 34 && (adx + ady / 2) < 42) {
                bool outer = (adx >= 26 || ady >= 26 || (adx + ady / 2) >= 34);
                bool inner = (adx < 14 && ady < 14);
                if (outer) { r = 185; g = 176; b = 250; }
                else if (inner) { r = 148; g = 132; b = 235; }
            }
            int off = (y * COVER_W + x) * 3;
            rgb[off + 0] = r; rgb[off + 1] = g; rgb[off + 2] = b;
        }
    }
    s_placeholder_buf = (u8 *)memalign(32, COVER_BYTES);
    if (s_placeholder_buf) {
        scale_bilinear_rgb565(rgb, COVER_W, COVER_H, COVER_W, COVER_H, s_placeholder_buf);
        DCFlushRange(s_placeholder_buf, COVER_BYTES);
        GX_InitTexObj(&s_placeholder_tex, s_placeholder_buf, COVER_W, COVER_H,
                      GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
        GX_InitTexObjFilterMode(&s_placeholder_tex, GX_LINEAR, GX_LINEAR);
    }

    /* 2. Optical Drive Box placeholder */
    for (int y = 0; y < COVER_H; y++) {
        for (int x = 0; x < COVER_W; x++) {
            u8 r = 20, g = 22, b = 46;
            if (y < 32) { r = 16; g = 16; b = 26; }
            if (y == 32 || y == 33) { r = 140; g = 190; b = 255; }
            int dx = x - COVER_W / 2, dy = y - 124;
            int d2 = dx * dx + dy * dy;
            if (d2 < 52 * 52 && d2 > 14 * 14) {
                int sheen = ((dx + dy) / 2) & 0x3F;
                r = (u8)(150 + sheen); g = (u8)(165 + sheen); b = (u8)(195 + (sheen * 3) / 4);
                if (d2 < 20 * 20 || d2 > 49 * 49) { r = 90; g = 98; b = 135; }
            }
            int off = (y * COVER_W + x) * 3;
            rgb[off + 0] = r; rgb[off + 1] = g; rgb[off + 2] = b;
        }
    }
    s_disc_buf = (u8 *)memalign(32, COVER_BYTES);
    if (s_disc_buf) {
        scale_bilinear_rgb565(rgb, COVER_W, COVER_H, COVER_W, COVER_H, s_disc_buf);
        DCFlushRange(s_disc_buf, COVER_BYTES);
        GX_InitTexObj(&s_disc_tex, s_disc_buf, COVER_W, COVER_H,
                      GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
        GX_InitTexObjFilterMode(&s_disc_tex, GX_LINEAR, GX_LINEAR);
    }
    free(rgb);

    /* 3. Procedural shimmering Silver/Indigo GameCube Mini-Disc (circular RGBA) */
    u8 *rgba = (u8 *)malloc(DISC_ART_W * DISC_ART_H * 4);
    if (rgba) {
        for (int y = 0; y < DISC_ART_H; y++) {
            for (int x = 0; x < DISC_ART_W; x++) {
                int dx = x - DISC_ART_W / 2, dy = y - DISC_ART_H / 2;
                int d2 = dx * dx + dy * dy;
                u8 r = 0, g = 0, b = 0, a = 0;
                if (d2 <= 76 * 76 && d2 >= 16 * 16) {
                    a = 255;
                    if (d2 < 24 * 24) {
                        r = 140; g = 145; b = 170; /* clear inner plastic hub */
                    } else if (d2 > 71 * 71) {
                        r = 72; g = 58; b = 160;   /* indigo rim */
                    } else {
                        int sheen = ((dx * 2 + dy) / 3) & 0x3F;
                        r = (u8)(135 + sheen);
                        g = (u8)(132 + sheen);
                        b = (u8)(195 + (sheen * 3) / 4);
                        if (dy < -18) { r = (u8)(r * 65 / 100); g = (u8)(g * 55 / 100); }
                    }
                }
                int off = (y * DISC_ART_W + x) * 4;
                rgba[off + 0] = r; rgba[off + 1] = g; rgba[off + 2] = b; rgba[off + 3] = a;
            }
        }
        s_disc_fallback_buf = (u8 *)memalign(32, DISC_ART_BYTES);
        if (s_disc_fallback_buf) {
            scale_rgba_to_disc_rgb5a3(rgba, DISC_ART_W, DISC_ART_H, s_disc_fallback_buf);
            DCFlushRange(s_disc_fallback_buf, DISC_ART_BYTES);
            GX_InitTexObj(&s_disc_fallback_tex, s_disc_fallback_buf, DISC_ART_W, DISC_ART_H,
                          GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
            GX_InitTexObjFilterMode(&s_disc_fallback_tex, GX_LINEAR, GX_LINEAR);
        }
        free(rgba);
    }
}

static bool find_art_on_disk(const char *id6, const char **dirs, int n_dirs, char *path_out, int path_sz) {
    static const char *EXTS[2] = { "png", "jpg" };
    for (int d = 0; d < n_dirs; d++) {
        for (int e = 0; e < 2; e++) {
            snprintf(path_out, path_sz, "%s/%.6s.%s", dirs[d], id6, EXTS[e]);
            struct stat st;
            if (stat(path_out, &st) == 0 && st.st_size > 128) return true;
        }
    }
    return false;
}

static bool find_cover_on_disk(const char *id6, char *path_out, int path_sz) {
    static const char *DIRS[] = {
        COVER_SAVE_DIR,
        "sd:/apps/nintendont_cf/covers",
        "sd:/apps/nintendont/covers",
        "sd:/images",
        "sd:/images/2D",
        "sd:/apps/usbloader_gx/images",
        "sd:/apps/usbloader_gx/images/2D",
        "usb:/apps/nintendoesnt/covers",
        "usb:/images",
        "usb:/apps/nintendont_cf/covers",
        "usb:/apps/usbloader_gx/images"
    };
    return find_art_on_disk(id6, DIRS, (int)(sizeof(DIRS) / sizeof(DIRS[0])), path_out, path_sz);
}

static bool find_full_cover_on_disk(const char *id6, char *path_out, int path_sz) {
    static const char *DIRS[] = {
        FULL_SAVE_DIR,
        "sd:/apps/nintendont_cf/covers_full",
        "sd:/images/full",
        "sd:/apps/usbloader_gx/images/full",
        "usb:/apps/nintendoesnt/covers_full",
        "usb:/images/full",
        "usb:/apps/nintendont_cf/covers_full"
    };
    return find_art_on_disk(id6, DIRS, (int)(sizeof(DIRS) / sizeof(DIRS[0])), path_out, path_sz);
}

static bool find_disc_art_on_disk(const char *id6, char *path_out, int path_sz) {
    static const char *DIRS[] = {
        DISC_SAVE_DIR,
        "sd:/apps/nintendont_cf/covers_disc",
        "sd:/images/disc",
        "sd:/apps/usbloader_gx/images/disc",
        "usb:/apps/nintendoesnt/covers_disc",
        "usb:/images/disc",
        "usb:/apps/nintendont_cf/covers_disc"
    };
    return find_art_on_disk(id6, DIRS, (int)(sizeof(DIRS) / sizeof(DIRS[0])), path_out, path_sz);
}

static bool download_gametdb_art(const char *kind, const char *id6, const char *save_dir, int max_bytes) {
    char ip[32] = {0}, err[96] = {0};
    if (!net_ensure_initialized(ip, sizeof(ip), err, sizeof(err))) return false;

    mkdir("sd:/apps", 0777);
    mkdir("sd:/apps/nintendoesnt", 0777);
    mkdir(save_dir, 0777);

    const char *reg = games_gametdb_region(id6);
    const char *try_regs[3] = { reg, "US", "EN" };

    for (int r = 0; r < 3; r++) {
        if (r > 0 && strcmp(try_regs[r], try_regs[0]) == 0) continue;
        char url[192];
        snprintf(url, sizeof(url), "http://art.gametdb.com/wii/%s/%s/%.6s.png", kind, try_regs[r], id6);
        u8 *body = NULL;
        int blen = 0;
        int code = net_http_get(url, &body, &blen, NULL, max_bytes, 8000);
        if (code == 200 && body && blen > 256) {
            char dst[160];
            snprintf(dst, sizeof(dst), "%s/%.6s.png", save_dir, id6);
            FILE *f = fopen(dst, "wb");
            if (f) {
                fwrite(body, 1, (size_t)blen, f);
                fclose(f);
            }
            free(body);
            return true;
        }
        if (body) free(body);
    }
    return false;
}

static u8 *read_file_bytes(const char *path, int max_bytes, int *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 128 || sz > max_bytes) { fclose(f); return NULL; }
    u8 *buf = (u8 *)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    size_t nr = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    *out_len = (int)nr;
    return buf;
}

static void process_inspect_request(const char *id6) {
    char fpath[256] = {0}, dpath[256] = {0};
    bool has_full = find_full_cover_on_disk(id6, fpath, sizeof(fpath));
    bool has_disc = find_disc_art_on_disk(id6, dpath, sizeof(dpath));

    if (!has_full) {
        LWP_MutexLock(s_mtx);
        snprintf(s_insp.status_msg, sizeof(s_insp.status_msg), "Fetching Back+Spine art...");
        LWP_MutexUnlock(s_mtx);
        if (download_gametdb_art("coverfull", id6, FULL_SAVE_DIR, 1100 * 1024)) {
            has_full = find_full_cover_on_disk(id6, fpath, sizeof(fpath));
        }
    }

    bool full_loaded = false;
    if (has_full && s_full_buf) {
        int raw_len = 0;
        u8 *raw = read_file_bytes(fpath, 1100 * 1024, &raw_len);
        if (raw) {
            int iw = 0, ih = 0, ic = 0;
            u8 *rgb = stbi_load_from_memory(raw, raw_len, &iw, &ih, &ic, 3);
            free(raw);
            if (rgb && iw >= 64 && ih >= 64) {
                u8 *tmp = (u8 *)memalign(32, FULL_COVER_BYTES);
                if (tmp) {
                    scale_bilinear_rgb565(rgb, iw, ih, FULL_COVER_W, FULL_COVER_H, tmp);
                    LWP_MutexLock(s_mtx);
                    memcpy(s_full_buf, tmp, FULL_COVER_BYTES);
                    DCFlushRange(s_full_buf, FULL_COVER_BYTES);
                    GX_InitTexObj(&s_full_tex, s_full_buf, FULL_COVER_W, FULL_COVER_H,
                                  GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
                    GX_InitTexObjFilterMode(&s_full_tex, GX_LINEAR, GX_LINEAR);
                    s_insp.has_full_cover = true;
                    full_loaded = true;
                    LWP_MutexUnlock(s_mtx);
                    free(tmp);
                }
                stbi_image_free(rgb);
            } else if (rgb) {
                stbi_image_free(rgb);
            }
        }
    }

    if (!has_disc) {
        LWP_MutexLock(s_mtx);
        snprintf(s_insp.status_msg, sizeof(s_insp.status_msg), "Fetching Mini-Disc art...");
        LWP_MutexUnlock(s_mtx);
        if (download_gametdb_art("disc", id6, DISC_SAVE_DIR, 256 * 1024)) {
            has_disc = find_disc_art_on_disk(id6, dpath, sizeof(dpath));
        }
    }

    bool disc_loaded = false;
    if (has_disc && s_disc_art_buf) {
        int raw_len = 0;
        u8 *raw = read_file_bytes(dpath, 256 * 1024, &raw_len);
        if (raw) {
            int iw = 0, ih = 0, ic = 0;
            u8 *rgba = stbi_load_from_memory(raw, raw_len, &iw, &ih, &ic, 4);
            free(raw);
            if (rgba && iw >= 32 && ih >= 32) {
                u8 *tmp = (u8 *)memalign(32, DISC_ART_BYTES);
                if (tmp) {
                    scale_rgba_to_disc_rgb5a3(rgba, iw, ih, tmp);
                    LWP_MutexLock(s_mtx);
                    memcpy(s_disc_art_buf, tmp, DISC_ART_BYTES);
                    DCFlushRange(s_disc_art_buf, DISC_ART_BYTES);
                    GX_InitTexObj(&s_disc_art_tex, s_disc_art_buf, DISC_ART_W, DISC_ART_H,
                                  GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
                    GX_InitTexObjFilterMode(&s_disc_art_tex, GX_LINEAR, GX_LINEAR);
                    s_insp.has_disc_art = true;
                    disc_loaded = true;
                    LWP_MutexUnlock(s_mtx);
                    free(tmp);
                }
                stbi_image_free(rgba);
            } else if (rgba) {
                stbi_image_free(rgba);
            }
        }
    }

    LWP_MutexLock(s_mtx);
    s_insp.loading = false;
    if (full_loaded && disc_loaded) snprintf(s_insp.status_msg, sizeof(s_insp.status_msg), "360 Full Box + Mini-Disc Ready");
    else if (full_loaded)           snprintf(s_insp.status_msg, sizeof(s_insp.status_msg), "360 Full Box Art Ready");
    else                            snprintf(s_insp.status_msg, sizeof(s_insp.status_msg), "3D Box Inspect (Wi-Fi for Back Art)");
    LWP_MutexUnlock(s_mtx);
}

static int find_slot_by_id_locked(const char *id6) {
    for (int i = 0; i < CACHE_SLOTS; i++) {
        if (s_slots[i].valid && strcmp(s_slots[i].id, id6) == 0) return i;
    }
    return -1;
}

static bool is_missing_locked(const char *id6) {
    for (int i = 0; i < MISSING_SLOTS; i++) {
        if (s_missing[i][0] && strcmp(s_missing[i], id6) == 0) return true;
    }
    return false;
}

static void mark_missing_locked(const char *id6) {
    if (is_missing_locked(id6)) return;
    snprintf(s_missing[s_missing_next], sizeof(s_missing[0]), "%.6s", id6);
    s_missing_next = (s_missing_next + 1) % MISSING_SLOTS;
}

static void unmark_missing_locked(const char *id6) {
    for (int i = 0; i < MISSING_SLOTS; i++) {
        if (s_missing[i][0] && strcmp(s_missing[i], id6) == 0) s_missing[i][0] = '\0';
    }
}

static u32 s_cur_frame_tick = 0;

/* True if the slot was handed to the renderer recently enough that the GPU
 * may still be reading its texture memory. Unsigned subtraction is wrap-safe. */
static bool slot_is_hot_locked(int i) {
    return (u32)(s_cur_frame_tick - s_slots[i].last_used) < HOT_FRAMES;
}

/* True if the slot holds a cover inside the current prefetch window. */
static bool slot_is_wanted_locked(int i) {
    const GameLibrary *lib = s_lib_ref;
    const int *view = s_view_ref;
    int cnt = s_view_cnt_ref;
    if (!lib || !view || !s_slots[i].valid) return false;
    int focus = s_focus_vidx;
    for (int d = -PREFETCH_SPAN; d <= PREFETCH_SPAN; d++) {
        int vi = focus + d;
        if (vi < 0 || vi >= cnt) continue;
        int li = view[vi];
        if (li < 0 || li >= lib->count) continue;
        if (strcmp(lib->items[li].id, s_slots[i].id) == 0) return true;
    }
    return false;
}

/* Returns a free slot, else the least-recently-drawn slot that is neither on
 * screen nor in the prefetch window. Returns -1 if every slot is in use:
 * the caller then skips loading instead of overwriting a visible cover. */
static int pick_lru_slot_locked(void) {
    for (int i = 0; i < CACHE_SLOTS; i++) {
        if (!s_slots[i].valid && s_slots[i].buf && !slot_is_hot_locked(i)) return i;
    }
    int best = -1;
    u32 best_age = 0;
    for (int i = 0; i < CACHE_SLOTS; i++) {
        if (!s_slots[i].buf) continue;
        if (slot_is_hot_locked(i) || slot_is_wanted_locked(i)) continue;
        u32 age = (u32)(s_cur_frame_tick - s_slots[i].last_used);
        if (best < 0 || age > best_age) { best_age = age; best = i; }
    }
    return best;
}

/* Returns false if nothing could be done (cache full of visible covers). */
static bool load_cover_into_cache(const char *id6) {
    char path[256];
    if (!find_cover_on_disk(id6, path, sizeof(path))) {
        LWP_MutexLock(s_mtx);
        mark_missing_locked(id6);
        LWP_MutexUnlock(s_mtx);
        return true;
    }

    /* Bail out early (before decoding) if there is nowhere safe to put it. */
    LWP_MutexLock(s_mtx);
    int probe = pick_lru_slot_locked();
    LWP_MutexUnlock(s_mtx);
    if (probe < 0) return false;

    int raw_len = 0;
    u8 *raw = read_file_bytes(path, 512 * 1024, &raw_len);
    if (!raw) {
        LWP_MutexLock(s_mtx);
        mark_missing_locked(id6);
        LWP_MutexUnlock(s_mtx);
        return true;
    }

    int iw = 0, ih = 0, ic = 0;
    u8 *rgb = stbi_load_from_memory(raw, raw_len, &iw, &ih, &ic, 3);
    free(raw);
    if (!rgb || iw < 16 || ih < 16) {
        if (rgb) stbi_image_free(rgb);
        LWP_MutexLock(s_mtx);
        mark_missing_locked(id6); /* corrupt file: don't retry every frame */
        LWP_MutexUnlock(s_mtx);
        return true;
    }

    u8 *tmp_gx = (u8 *)memalign(32, COVER_BYTES);
    if (tmp_gx) {
        scale_bilinear_rgb565(rgb, iw, ih, COVER_W, COVER_H, tmp_gx);
        LWP_MutexLock(s_mtx);
        if (find_slot_by_id_locked(id6) < 0) {
            /* Re-pick under the lock: the set of hot slots may have changed
             * while we were decoding. */
            int slot = pick_lru_slot_locked();
            if (slot >= 0) {
                /* Invalidate first so the renderer can't pick this slot up
                 * half-written, then copy, flush, and publish. */
                s_slots[slot].valid = false;
                memcpy(s_slots[slot].buf, tmp_gx, COVER_BYTES);
                DCFlushRange(s_slots[slot].buf, COVER_BYTES);
                snprintf(s_slots[slot].id, sizeof(s_slots[slot].id), "%.6s", id6);
                s_slots[slot].last_used = s_cur_frame_tick;
                s_slots[slot].valid = true;
            }
        }
        LWP_MutexUnlock(s_mtx);
        free(tmp_gx);
    }
    stbi_image_free(rgb);
    return true;
}

static void *loader_thread_fn(void *arg) {
    (void)arg;

    while (!s_stop_loader) {
        /* Highest priority: on-demand 3D Inspect full-box + mini-disc request */
        if (s_insp_req_pending) {
            char req_id[8] = {0};
            LWP_MutexLock(s_mtx);
            snprintf(req_id, sizeof(req_id), "%.6s", s_insp_req_id);
            s_insp_req_pending = false;
            LWP_MutexUnlock(s_mtx);
            if (req_id[0]) process_inspect_request(req_id);
            continue;
        }

        const GameLibrary *lib = s_lib_ref;
        const int *view = s_view_ref;
        int cnt = s_view_cnt_ref;
        int focus = s_focus_vidx;
        bool did_work = false;

        if (lib && view && cnt > 0) {
            /* Walk outward from the centre in VIEW order (what is on screen). */
            for (int k = 0; k <= 2 * PREFETCH_SPAN && !s_stop_loader && !s_insp_req_pending; k++) {
                int off = (k == 0) ? 0 : ((k & 1) ? (k + 1) / 2 : -(k / 2));
                int vi = focus + off;
                if (vi < 0 || vi >= cnt) continue;
                int li = view[vi];
                if (li < 0 || li >= lib->count) continue;
                const GameEntry *g = &lib->items[li];
                if (g->fmt == FMT_DISC) continue;

                char id[8];
                snprintf(id, sizeof(id), "%.6s", g->id);

                LWP_MutexLock(s_mtx);
                bool have = find_slot_by_id_locked(id) >= 0 || is_missing_locked(id);
                LWP_MutexUnlock(s_mtx);

                if (!have) {
                    did_work = load_cover_into_cache(id);

                    break;
                }
            }
        }
        if (!did_work) usleep(40000);
    }
    return NULL;
}

static void *dl_thread_fn(void *arg) {
    const GameLibrary *lib = (const GameLibrary *)arg;
    char ip[32] = {0}, err[96] = {0};

    LWP_MutexLock(s_mtx);
    snprintf(s_dl_status.status_msg, sizeof(s_dl_status.status_msg), "Connecting to Wi-Fi...");
    LWP_MutexUnlock(s_mtx);

    if (!net_ensure_initialized(ip, sizeof(ip), err, sizeof(err))) {
        LWP_MutexLock(s_mtx);
        snprintf(s_dl_status.status_msg, sizeof(s_dl_status.status_msg), "Wi-Fi Error: %s", err);
        s_dl_status.running = false;
        LWP_MutexUnlock(s_mtx);
        return NULL;
    }

    mkdir("sd:/apps", 0777);
    mkdir("sd:/apps/nintendoesnt", 0777);
    mkdir(COVER_SAVE_DIR, 0777);

    int total = 0;
    for (int i = 0; i < lib->count; i++) {
        if (lib->items[i].fmt != FMT_DISC) total++;
    }

    LWP_MutexLock(s_mtx);
    s_dl_status.total = total;
    s_dl_status.done = 0;
    s_dl_status.downloaded = 0;
    LWP_MutexUnlock(s_mtx);

    for (int i = 0; i < lib->count && !s_stop_dl; i++) {
        const GameEntry *g = &lib->items[i];
        if (g->fmt == FMT_DISC) continue;

        LWP_MutexLock(s_mtx);
        snprintf(s_dl_status.current_name, sizeof(s_dl_status.current_name), "%.60s", g->name);
        LWP_MutexUnlock(s_mtx);

        char existing[256];
        if (!find_cover_on_disk(g->id, existing, sizeof(existing))) {
            if (download_gametdb_art("cover", g->id, COVER_SAVE_DIR, 512 * 1024)) {
                LWP_MutexLock(s_mtx);
                s_dl_status.downloaded++;
                unmark_missing_locked(g->id); /* loader will pick up the new file */
                LWP_MutexUnlock(s_mtx);
            }
        }

        LWP_MutexLock(s_mtx);
        s_dl_status.done++;
        snprintf(s_dl_status.status_msg, sizeof(s_dl_status.status_msg),
                 "Covers: %d/%d (%d new) - %.28s",
                 s_dl_status.done, s_dl_status.total, s_dl_status.downloaded, g->name);
        LWP_MutexUnlock(s_mtx);
    }

    LWP_MutexLock(s_mtx);
    snprintf(s_dl_status.status_msg, sizeof(s_dl_status.status_msg),
             "Covers complete! %d new cover(s) saved to SD", s_dl_status.downloaded);
    s_dl_status.running = false;
    LWP_MutexUnlock(s_mtx);
    return NULL;
}

void covers_init(void) {
    if (s_mtx != LWP_MUTEX_NULL) return;
    LWP_MutexInit(&s_mtx, false);
    memset(s_slots, 0, sizeof(s_slots));
    memset(&s_dl_status, 0, sizeof(s_dl_status));
    memset(&s_insp, 0, sizeof(s_insp));

    build_placeholder_textures();

    for (int i = 0; i < CACHE_SLOTS; i++) {
        s_slots[i].buf = (u8 *)memalign(32, COVER_BYTES);
        s_slots[i].last_used = 0u - 1000u; /* long ago: not hot at startup */
        if (s_slots[i].buf) {
            memset(s_slots[i].buf, 0, COVER_BYTES);
            GX_InitTexObj(&s_slots[i].tex, s_slots[i].buf, COVER_W, COVER_H,
                          GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
            GX_InitTexObjFilterMode(&s_slots[i].tex, GX_LINEAR, GX_LINEAR);
        }
    }

    s_full_buf     = (u8 *)memalign(32, FULL_COVER_BYTES);
    s_disc_art_buf = (u8 *)memalign(32, DISC_ART_BYTES);

    s_stop_loader = false;
    LWP_CreateThread(&s_loader_thread, loader_thread_fn, NULL,
                     s_loader_stack, sizeof(s_loader_stack), 40);
}

void covers_shutdown(void) {
    covers_stop_download();
    s_stop_loader = true;
    if (s_loader_thread != LWP_THREAD_NULL) {
        LWP_JoinThread(s_loader_thread, NULL);
        s_loader_thread = LWP_THREAD_NULL;
    }
}

void covers_clear_cache(void) {
    if (s_mtx == LWP_MUTEX_NULL) return;
    LWP_MutexLock(s_mtx);
    for (int i = 0; i < CACHE_SLOTS; i++) {
        /* Keep last_used: a slot drawn moments ago stays "hot" so the loader
         * won't overwrite memory the GPU may still be reading. */
        s_slots[i].valid = false;
        s_slots[i].id[0] = '\0';
    }
    memset(s_missing, 0, sizeof(s_missing));
    LWP_MutexUnlock(s_mtx);
}

void covers_update_focus(const GameLibrary *lib, const int *view_idx, int view_cnt, int sel_vidx) {
    s_lib_ref = lib;
    s_view_ref = view_idx;
    s_view_cnt_ref = view_cnt;
    s_focus_vidx = sel_vidx;
}

GXTexObj *covers_get_tex(const GameEntry *game, u32 frame_tick) {
    if (!game) return &s_placeholder_tex;
    if (game->fmt == FMT_DISC) return &s_disc_tex;
    if (s_mtx == LWP_MUTEX_NULL) return &s_placeholder_tex;

    GXTexObj *res = &s_placeholder_tex;
    LWP_MutexLock(s_mtx);
    s_cur_frame_tick = frame_tick;
    int slot = find_slot_by_id_locked(game->id);
    if (slot >= 0 && s_slots[slot].valid) {
        s_slots[slot].last_used = frame_tick;
        res = &s_slots[slot].tex;
    }
    LWP_MutexUnlock(s_mtx);
    return res;
}

void covers_start_download_all(const GameLibrary *lib) {
    if (!lib || lib->count <= 0) return;
    LWP_MutexLock(s_mtx);
    if (s_dl_status.running) { LWP_MutexUnlock(s_mtx); return; }
    memset(&s_dl_status, 0, sizeof(s_dl_status));
    s_dl_status.running = true;
    snprintf(s_dl_status.status_msg, sizeof(s_dl_status.status_msg), "Starting GameTDB cover download...");
    LWP_MutexUnlock(s_mtx);

    s_stop_dl = false;
    if (s_dl_thread != LWP_THREAD_NULL) {
        LWP_JoinThread(s_dl_thread, NULL);
        s_dl_thread = LWP_THREAD_NULL;
    }
    LWP_CreateThread(&s_dl_thread, dl_thread_fn, (void *)lib,
                     s_dl_stack, sizeof(s_dl_stack), 32);
}

void covers_stop_download(void) {
    s_stop_dl = true;
    if (s_dl_thread != LWP_THREAD_NULL) {
        LWP_JoinThread(s_dl_thread, NULL);
        s_dl_thread = LWP_THREAD_NULL;
    }
}

void covers_get_dl_status(CoverDlStatus *out) {
    if (!out) return;
    if (s_mtx == LWP_MUTEX_NULL) { memset(out, 0, sizeof(*out)); return; }
    LWP_MutexLock(s_mtx);
    *out = s_dl_status;
    LWP_MutexUnlock(s_mtx);
}

void covers_request_inspect(const GameEntry *game) {
    if (!game || game->fmt == FMT_DISC || s_mtx == LWP_MUTEX_NULL) return;
    LWP_MutexLock(s_mtx);
    if (strcmp(s_insp.id, game->id) == 0 && (s_insp.has_full_cover || s_insp.loading)) {
        LWP_MutexUnlock(s_mtx);
        return;
    }
    memset(&s_insp, 0, sizeof(s_insp));
    snprintf(s_insp.id, sizeof(s_insp.id), "%.6s", game->id);
    s_insp.loading = true;
    snprintf(s_insp.status_msg, sizeof(s_insp.status_msg), "Loading Back Cover & Mini-Disc...");
    snprintf(s_insp_req_id, sizeof(s_insp_req_id), "%.6s", game->id);
    s_insp_req_pending = true;
    LWP_MutexUnlock(s_mtx);
}

void covers_get_inspect_tex(const char *id6, GXTexObj **out_full, GXTexObj **out_disc,
                            InspectArtStatus *out_status) {
    if (out_full) *out_full = NULL;
    if (out_disc) *out_disc = &s_disc_fallback_tex;
    if (out_status) memset(out_status, 0, sizeof(*out_status));
    if (s_mtx == LWP_MUTEX_NULL || !id6) return;

    LWP_MutexLock(s_mtx);
    if (strcmp(s_insp.id, id6) == 0) {
        if (out_full && s_insp.has_full_cover) *out_full = &s_full_tex;
        if (out_disc && s_insp.has_disc_art)   *out_disc = &s_disc_art_tex;
        if (out_status) *out_status = s_insp;
    }
    LWP_MutexUnlock(s_mtx);
}
