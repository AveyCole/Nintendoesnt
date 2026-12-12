#include "ui.h"
#include "gfx.h"
#include "games.h"
#include "covers.h"
#include "nincfg.h"
#include "profiles.h"
#include "cheats.h"
#include "online.h"
#include "sound.h"
#include "usbpad.h"

#include <gccore.h>
#include <wiiuse/wpad.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * GameCube IPL BIOS Palette Constants (2001 Indigo / Lavender / Ice-Cyan)
 * ========================================================================= */
#define IPL_WHITE      RGBA(244, 245, 255, 255)
#define IPL_SILVER     RGBA(198, 204, 232, 255)
#define IPL_MUTED      RGBA(146, 152, 196, 235)
#define IPL_LAVENDER   RGBA(186, 174, 255, 255)
#define IPL_INDIGO_HI  RGBA(120, 98, 248, 255)
#define IPL_INDIGO_LO  RGBA(66, 48, 172, 255)
#define IPL_CYAN       RGBA(126, 228, 255, 255)
#define IPL_GREEN      RGBA(126, 245, 182, 255)
#define IPL_AMBER      RGBA(255, 214, 102, 255)
#define IPL_RED        RGBA(255, 118, 126, 255)

typedef enum {
    SCR_MAIN = 0,
    SCR_INSPECT,
    SCR_GAME_OPTS,
    SCR_SETTINGS,
    SCR_DISC_PICK,
    SCR_ONLINE,
    SCR_CHEATS,
    SCR_USBMAP,
    SCR_TEXT_EDIT
} AppScreen;

typedef enum {
    VIEW_IPL_RING = 0, /* Spinning 3D GameCube + Orbiting 3D Game Ring */
    VIEW_IPL_FLOW = 1  /* Minimalist GameCube IPL 3D Cover Flow */
} ViewMode;

typedef enum {
    FILT_ALL = 0,
    FILT_FAV,
    FILT_RECENT,
    FILT_MULTIDISC,
    FILT_BBA,
    FILT_SAVES,
    FILT_COUNT
} FilterMode;

static const char *FILT_LABELS[FILT_COUNT] = {
    "ALL", "*FAV", "RECENT", "2-DISC", "BBA", "SAVES"
};

typedef enum {
    EDIT_NONE = 0,
    EDIT_RELAY_HOST,
    EDIT_ROOM_CODE,
    EDIT_NICKNAME
} TextEditTarget;

typedef struct {
    bool left_down, right_down, up_down, down_down;
    bool left_held, right_held, up_held, down_held;
    bool a, a_held, b, plus, minus, one, two, home;
    bool ir_valid;
    f32  ir_x, ir_y;
    f32  accel_roll;
} InputState;

static f32  s_cur_x = 320.0f;
static f32  s_cur_y = 240.0f;
static bool s_ir_seen = false;

/* Edge-trigger + smooth hold-repeat for GameCube/USB analog stick & D-Pad menu nav */
static int s_rep_up = 0, s_rep_down = 0, s_rep_left = 0, s_rep_right = 0;
static u32 s_usb_prev = 0;

static bool dir_pulse(bool raw_down, bool raw_held, int *rep) {
    if (raw_down) {
        *rep = 1;
        return true;
    }
    if (raw_held) {
        (*rep)++;
        if (*rep == 1) return true; /* Analog stick crossed threshold -> immediate pulse! */
        if (*rep >= 16 && ((*rep - 16) % 6) == 0) return true;
        return false;
    }
    *rep = 0;
    return false;
}

static void read_inputs(InputState *in, bool ir_enabled) {
    memset(in, 0, sizeof(*in));
    WPAD_ScanPads();
    PAD_ScanPads();

    UsbPadState up;
    usbpad_poll(&up);
    u32 uh = up.connected ? up.held : 0;
    u32 ud = uh & ~s_usb_prev;
    s_usb_prev = uh;

    u32 wd = WPAD_ButtonsDown(0);
    u32 wh = WPAD_ButtonsHeld(0);
    u16 gd = PAD_ButtonsDown(0);
    u16 gh = PAD_ButtonsHeld(0);
    s8  gx = PAD_StickX(0);
    s8  gy = PAD_StickY(0);

    bool raw_ld = (wd & (WPAD_BUTTON_LEFT  | WPAD_CLASSIC_BUTTON_LEFT))  || (gd & PAD_BUTTON_LEFT)  || (ud & USBPAD_LEFT);
    bool raw_rd = (wd & (WPAD_BUTTON_RIGHT | WPAD_CLASSIC_BUTTON_RIGHT)) || (gd & PAD_BUTTON_RIGHT) || (ud & USBPAD_RIGHT);
    bool raw_ud = (wd & (WPAD_BUTTON_UP    | WPAD_CLASSIC_BUTTON_UP))    || (gd & PAD_BUTTON_UP)    || (ud & USBPAD_UP);
    bool raw_dd = (wd & (WPAD_BUTTON_DOWN  | WPAD_CLASSIC_BUTTON_DOWN))  || (gd & PAD_BUTTON_DOWN)  || (ud & USBPAD_DOWN);

    in->left_held  = (wh & (WPAD_BUTTON_LEFT  | WPAD_CLASSIC_BUTTON_LEFT))  || (gh & PAD_BUTTON_LEFT)  || (gx < -45) || (uh & USBPAD_LEFT)  || (up.connected && up.lx < -45);
    in->right_held = (wh & (WPAD_BUTTON_RIGHT | WPAD_CLASSIC_BUTTON_RIGHT)) || (gh & PAD_BUTTON_RIGHT) || (gx > 45)  || (uh & USBPAD_RIGHT) || (up.connected && up.lx > 45);
    in->up_held    = (wh & (WPAD_BUTTON_UP    | WPAD_CLASSIC_BUTTON_UP))    || (gh & PAD_BUTTON_UP)    || (gy > 45)  || (uh & USBPAD_UP)    || (up.connected && up.ly > 45);
    in->down_held  = (wh & (WPAD_BUTTON_DOWN  | WPAD_CLASSIC_BUTTON_DOWN))  || (gh & PAD_BUTTON_DOWN)  || (gy < -45) || (uh & USBPAD_DOWN)  || (up.connected && up.ly < -45);

    in->left_down  = dir_pulse(raw_ld, in->left_held,  &s_rep_left);
    in->right_down = dir_pulse(raw_rd, in->right_held, &s_rep_right);
    in->up_down    = dir_pulse(raw_ud, in->up_held,    &s_rep_up);
    in->down_down  = dir_pulse(raw_dd, in->down_held,  &s_rep_down);

    in->a      = (wd & (WPAD_BUTTON_A     | WPAD_CLASSIC_BUTTON_A))     || (gd & PAD_BUTTON_A)     || (ud & USBPAD_A);
    in->a_held = (wh & (WPAD_BUTTON_A     | WPAD_CLASSIC_BUTTON_A))     || (gh & PAD_BUTTON_A)     || (uh & USBPAD_A);
    in->b      = (wd & (WPAD_BUTTON_B     | WPAD_CLASSIC_BUTTON_B))     || (gd & PAD_BUTTON_B)     || (ud & USBPAD_B);
    in->plus   = (wd & (WPAD_BUTTON_PLUS  | WPAD_CLASSIC_BUTTON_PLUS))  || (gd & PAD_TRIGGER_R)    || (ud & USBPAD_R);
    in->minus  = (wd & (WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_MINUS)) || (gd & PAD_TRIGGER_L)    || (ud & USBPAD_L);
    in->one    = (wd & (WPAD_BUTTON_1     | WPAD_CLASSIC_BUTTON_X))     || (gd & PAD_BUTTON_X)     || (ud & USBPAD_X);
    in->two    = (wd & (WPAD_BUTTON_2     | WPAD_CLASSIC_BUTTON_Y))     || (gd & PAD_BUTTON_Y)     || (ud & USBPAD_Y);
    in->home   = (wd & (WPAD_BUTTON_HOME  | WPAD_CLASSIC_BUTTON_HOME))  || (gd & PAD_BUTTON_START) || (ud & USBPAD_START);

    if (ir_enabled) {
        ir_t ir;
        WPAD_IR(0, &ir);
        if (ir.valid) {
            f32 tx = ir.x < 0 ? 0 : (ir.x > SCREEN_W - 1 ? SCREEN_W - 1 : ir.x);
            f32 ty = ir.y < 0 ? 0 : (ir.y > SCREEN_H - 1 ? SCREEN_H - 1 : ir.y);
            if (!s_ir_seen) { s_cur_x = tx; s_cur_y = ty; s_ir_seen = true; }
            else { s_cur_x += (tx - s_cur_x) * 0.45f; s_cur_y += (ty - s_cur_y) * 0.45f; }
            in->ir_valid = true;
            in->ir_x = s_cur_x;
            in->ir_y = s_cur_y;
        }
    }

    vec3w_t acc;
    WPAD_Accel(0, &acc);
    if (acc.x > 100 && acc.x < 920) {
        f32 roll = ((f32)acc.x - 512.0f) / 140.0f;
        if (fabsf(roll) > 0.25f) {
            if (roll > 1.0f) roll = 1.0f;
            if (roll < -1.0f) roll = -1.0f;
            in->accel_roll = roll;
        }
    }
}

static bool pt_in(f32 px, f32 py, f32 x, f32 y, f32 w, f32 h) {
    return (px >= x && px <= x + w && py >= y && py <= y + h);
}

/* Filtered view indices into GameLibrary */
static int s_view_idx[MAX_GAMES];
static int s_view_cnt = 0;

static const GameLibrary *s_sort_lib = NULL;
static int cmp_recent_idx(const void *a, const void *b) {
    int ia = *(const int *)a;
    int ib = *(const int *)b;
    u32 sa = s_sort_lib->items[ia].last_played_seq;
    u32 sb = s_sort_lib->items[ib].last_played_seq;
    if (sb > sa) return 1;
    if (sb < sa) return -1;
    return ia - ib;
}

static void rebuild_filter_view(const GameLibrary *lib, FilterMode fm, int *sel_vidx, f32 *cur_scroll) {
    int prev_lib_idx = (*sel_vidx >= 0 && *sel_vidx < s_view_cnt) ? s_view_idx[*sel_vidx] : -1;
    s_view_cnt = 0;

    for (int i = 0; i < lib->count; i++) {
        const GameEntry *g = &lib->items[i];
        bool keep = false;
        switch (fm) {
            case FILT_ALL:       keep = true; break;
            case FILT_FAV:       keep = g->is_favorite; break;
            case FILT_RECENT:    keep = (g->play_count > 0 || g->last_played_seq > 0); break;
            case FILT_MULTIDISC: keep = g->has_disc2; break;
            case FILT_BBA:       keep = (g->bba_mode > 0); break;
            case FILT_SAVES:     keep = g->has_save; break;
            default:             keep = true; break;
        }
        if (keep) s_view_idx[s_view_cnt++] = i;
    }

    if (fm == FILT_RECENT && s_view_cnt > 1) {
        s_sort_lib = lib;
        qsort(s_view_idx, (size_t)s_view_cnt, sizeof(int), cmp_recent_idx);
    }

    int new_sel = 0;
    if (prev_lib_idx >= 0) {
        for (int i = 0; i < s_view_cnt; i++) {
            if (s_view_idx[i] == prev_lib_idx) { new_sel = i; break; }
        }
    }
    *sel_vidx = (s_view_cnt > 0) ? new_sel : 0;
    *cur_scroll = (f32)(*sel_vidx);
}

/* =========================================================================
 * VIEW 1 (DEFAULT): GAMECUBE IPL SPINNING CUBE + 3D ORBITING RING
 * ========================================================================= */
typedef struct {
    int vi;
    f32 x, y, z, rot_y, scale;
    int bright;
} RingItem;

static void draw_ipl_orbit_ring(const GameLibrary *lib, f32 cur_scroll, u32 frame,
                                f32 cube_ry, f32 cube_rx) {
    const f32 CUBE_Z = -6.05f;
    const f32 CUBE_Y =  0.34f;
    const f32 RING_RX = 2.65f;
    const f32 RING_RZ = 2.15f;
    const f32 ANGLE_STEP = 0.56f; /* ~32 deg spacing around orbital ring */

    RingItem items[15];
    int count = 0;

    if (s_view_cnt > 0) {
        int center = (int)(cur_scroll + 0.5f);
        if (center < 0) center = 0;
        if (center >= s_view_cnt) center = s_view_cnt - 1;

        for (int off = -5; off <= 5; off++) {
            int vi = center + off;
            if (vi < 0 || vi >= s_view_cnt) continue;
            f32 d = (f32)vi - cur_scroll;
            f32 ang = d * ANGLE_STEP;
            if (fabsf(ang) > 2.95f) continue;

            f32 rx = sinf(ang) * RING_RX;
            f32 rz = CUBE_Z + cosf(ang) * RING_RZ;
            f32 ry = 0.08f + (1.0f - cosf(ang)) * 0.14f;
            if (fabsf(d) < 0.35f) {
                ry += sinf((f32)frame * 0.05f) * 0.03f * (1.0f - fabsf(d) / 0.35f);
            }

            /* Front cover faces viewer; orbiting covers curve along the ring */
            f32 rot_y = -ang * (180.0f / 3.14159265f) * 0.72f;
            f32 depth_t = (cosf(ang) + 1.0f) * 0.5f; /* 1.0 = front, 0.0 = back */
            f32 sc = 0.64f + depth_t * 0.34f;
            int br = 96 + (int)(depth_t * 159.0f);
            if (br > 255) br = 255;

            items[count].vi     = vi;
            items[count].x      = rx;
            items[count].y      = ry;
            items[count].z      = rz;
            items[count].rot_y  = rot_y;
            items[count].scale  = sc;
            items[count].bright = br;
            count++;
        }

        /* Sort ring items strictly back-to-front by Z */
        for (int i = 0; i < count - 1; i++) {
            for (int j = i + 1; j < count; j++) {
                if (items[i].z > items[j].z) {
                    RingItem tmp = items[i]; items[i] = items[j]; items[j] = tmp;
                }
            }
        }
    }

    /* 1. Draw rear half of the orbiting game ring (behind the spinning GameCube!) */
    int idx = 0;
    while (idx < count && items[idx].z < CUBE_Z) {
        const GameEntry *g = &lib->items[s_view_idx[items[idx].vi]];
        GXTexObj *tex = covers_get_tex(g, frame);
        GXColor spine = (g->bba_mode > 0) ? RGBA(52, 168, 240, 255) : RGBA(98, 80, 206, 255);
        gfx_draw_3d_case(items[idx].x, items[idx].y, items[idx].z,
                         items[idx].rot_y, items[idx].scale, tex, spine, (u8)items[idx].bright, true);
        idx++;
    }

    /* 2. Draw the Iconic Spinning 3D Translucent Indigo GameCube right in the center! */
    f32 bob = sinf((f32)frame * 0.032f) * 0.055f;
    gfx_draw_ipl_cube(0.0f, CUBE_Y + bob, CUBE_Z, cube_ry, cube_rx, 1.08f, 235);

    /* 3. Draw front half of the orbiting game ring (sweeping in front of the GameCube!) */
    while (idx < count) {
        const GameEntry *g = &lib->items[s_view_idx[items[idx].vi]];
        GXTexObj *tex = covers_get_tex(g, frame);
        GXColor spine = (g->bba_mode > 0) ? RGBA(52, 168, 240, 255) : RGBA(112, 92, 232, 255);
        gfx_draw_3d_case(items[idx].x, items[idx].y, items[idx].z,
                         items[idx].rot_y, items[idx].scale, tex, spine, (u8)items[idx].bright, true);
        idx++;
    }
}

/* =========================================================================
 * VIEW 2 (TOGGLE): MINIMALIST GAMECUBE IPL 3D COVER FLOW
 * ========================================================================= */
static void draw_ipl_coverflow(const GameLibrary *lib, f32 cur_scroll, u32 frame,
                               f32 cube_ry, f32 cube_rx) {
    /* Subtle miniature spinning GameCube floating in the cosmic background above the shelf */
    gfx_draw_ipl_cube(0.0f, 1.38f + sinf((f32)frame * 0.035f) * 0.03f, -7.2f,
                      cube_ry, cube_rx, 0.42f, 165);

    if (s_view_cnt <= 0) return;

    int center = (int)(cur_scroll + 0.5f);
    if (center < 0) center = 0;
    if (center >= s_view_cnt) center = s_view_cnt - 1;

    const int HALF_SPAN = 5;
    for (int dist = HALF_SPAN; dist >= 0; dist--) {
        for (int side = -1; side <= 1; side += 2) {
            if (dist == 0 && side == 1) continue;
            int vi = center + (dist * side);
            if (vi < 0 || vi >= s_view_cnt) continue;

            f32 d = (f32)vi - cur_scroll;
            f32 ad = fabsf(d);

            f32 x, z, rot_y, scale;
            if (ad < 1.0f) {
                f32 t = ad;
                x     = d * 1.56f;
                z     = -4.55f - t * 1.35f;
                rot_y = -d * 50.0f;
                scale = 1.00f - t * 0.12f;
            } else {
                f32 sign = (d > 0.0f) ? 1.0f : -1.0f;
                x     = sign * (1.56f + (ad - 1.0f) * 0.66f);
                z     = -5.90f - (ad - 1.0f) * 0.24f;
                rot_y = -sign * 54.0f;
                scale = 0.88f - (ad - 1.0f) * 0.03f;
            }

            f32 y = 0.06f;
            if (ad < 0.35f) {
                y += sinf((f32)frame * 0.045f) * 0.025f * (1.0f - ad / 0.35f);
            }

            int bright = 255 - (int)(ad * 28.0f);
            if (bright < 110) bright = 110;
            if (bright > 255) bright = 255;

            const GameEntry *g = &lib->items[s_view_idx[vi]];
            GXTexObj *tex = covers_get_tex(g, frame);
            GXColor spine = (g->bba_mode > 0) ? RGBA(52, 168, 240, 255) : RGBA(104, 86, 218, 255);

            gfx_draw_3d_case(x, y, z, rot_y, scale, tex, spine, (u8)bright, true);
        }
    }
}

static const char *mc_size_label(u8 blocks) {
    static const char *SIZES[6] = { "59 Blks", "123 Blks", "251 Blks", "507 Blks", "1019 Blks", "2043 Blks" };
    return (blocks < 6) ? SIZES[blocks] : "251 Blks";
}

static const char *width_label(int sc) {
    static char buf[16];
    if (sc < 0)  return "GLOBAL";
    if (sc == 0) return "AUTO";
    snprintf(buf, sizeof(buf), "%dpx", 600 + sc);
    return buf;
}

static int next_width_val(int cur, bool allow_global, int dir) {
    static const int VALS[] = { -1, 0, 40, 60, 80, 104, 120 };
    int start = allow_global ? 0 : 1;
    int count = (int)(sizeof(VALS) / sizeof(VALS[0]));
    int idx = start;
    for (int i = start; i < count; i++) {
        if (VALS[i] == cur) { idx = i; break; }
    }
    int span = count - start;
    idx = start + ((idx - start + dir + span) % span);
    return VALS[idx];
}

static const char *exit_target_label(int t) {
    switch (t) {
        case EXIT_PRIILOADER: return "PRIILOADER (AUTO)";
        case EXIT_NDNT_FWD:   return "NDNT CHANNEL";
        default:              return "HBC / LAUNCHER";
    }
}

static const char *pad_order_label(u32 mp) {
    switch (mp) {
        case 0:  return "USB / BT AS P1";
        case 1:  return "GC P1, USB P2";
        case 2:  return "GC P1-2, USB P3";
        case 3:  return "GC P1-3, USB P4";
        default: return "AUTO (GC FIRST)";
    }
}

static const char *net_prof_label(int p, bool allow_global) {
    if (allow_global && p < 0) return "GLOBAL";
    switch (p) {
        case 0: return "WII SLOT 1";
        case 1: return "WII SLOT 2";
        case 2: return "WII SLOT 3";
        default: return "WII SLOT 1";
    }
}

static void launch_game_now(const NIN_CFG *global_cfg, const AppPrefs *prefs,
                            GameLibrary *lib, int lib_idx,
                            const char *disc_override, bool force_bba,
                            bool keep_relay, const char *relay_badge,
                            char *err_msg, int err_sz) {
    const GameEntry *g = &lib->items[lib_idx];
    GameProfile prof;
    profiles_load(g->id, &prof);

    NIN_CFG merged;
    profiles_apply_to_nincfg(global_cfg, &prof, g, &merged);
    if (force_bba) {
        merged.Config |= NIN_CFG_BBA_EMU;
    }
    if (!keep_relay) {
        online_clear_relay_cfg(lib->usb_mounted);
    }

    profiles_record_launch(lib, lib_idx);
    sound_play(SFX_LAUNCH);

    /* Crisp 2-frame GameCube IPL launch transition */
    for (int f = 0; f < 2; f++) {
        gfx_begin_frame();
        gfx_ipl_backdrop((u32)f * 20);
        gfx_draw_ipl_cube(0.0f, 0.25f, -5.2f, 35.0f + f * 18.0f, 22.0f, 0.95f, 220);
        gfx_ipl_panel(92, 176, 456, 134, 12.0f);
        gfx_text_center(320, 194, 1.4f, IPL_LAVENDER, "BOOTING GAMECUBE DISC...");
        gfx_text_clipped(116, 232, 408, 1.3f, IPL_WHITE, g->name);

        char sub[112];
        snprintf(sub, sizeof(sub), "%s%s%s%s",
                 (disc_override && disc_override[0]) ? "Disc 2  |  " : "",
                 (relay_badge && relay_badge[0]) ? relay_badge : (g->has_profile ? "Per-Game Profile" : "Direct Autoboot"),
                 (merged.Config & NIN_CFG_BBA_EMU) ? " + BBA" : "",
                 (merged.Config & NIN_CFG_CHEATS)  ? " + Cheats" : "");
        gfx_text_center(320, 266, 0.98f, IPL_CYAN, sub);
        gfx_end_frame();
    }

    nincfg_launch_nintendont(&merged, g, disc_override, prefs ? prefs->exit_target : 0,
                             false, lib, err_msg, err_sz);
}

static int collect_bba_games(const GameLibrary *lib, int *out_idx, int max_out) {
    int n = 0;
    for (int i = 0; i < lib->count && n < max_out; i++) {
        if (lib->items[i].bba_mode > 0) out_idx[n++] = i;
    }
    return n;
}

static void random_room_code(char out[5], u32 seed) {
    static const char ALPHA[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    u32 x = seed ^ 0x9E3779B9u;
    for (int i = 0; i < 4; i++) {
        x = x * 1664525u + 1013904223u;
        out[i] = ALPHA[(x >> 16) % (sizeof(ALPHA) - 1)];
    }
    out[4] = '\0';
}

static const char *KB_KEYS[40] = {
    "1","2","3","4","5","6","7","8","9","0",
    "Q","W","E","R","T","Y","U","I","O","P",
    "A","S","D","F","G","H","J","K","L",".",
    "Z","X","C","V","B","N","M","-","<","OK"
};

void ui_run(void) {
    GameLibrary *lib = (GameLibrary *)calloc(1, sizeof(GameLibrary));
    if (!lib) return;

    games_mount_storage(lib);

    AppPrefs prefs;
    prefs_load(&prefs);
    sound_init(prefs.sfx_enabled, prefs.ambient_bgm);
    online_init();
    usbpad_init();

    NIN_CFG ncfg;
    bool loaded_cfg = nincfg_load(&ncfg, false);
    StorageDev start_dev = DEV_SD;
    if (loaded_cfg && (ncfg.Config & NIN_CFG_USB) && lib->usb_mounted) start_dev = DEV_USB;
    else if (!lib->sd_mounted && lib->usb_mounted) start_dev = DEV_USB;

    games_scan(lib, start_dev);
    if (start_dev == DEV_SD && lib->count <= 1 && lib->usb_mounted) {
        games_scan(lib, DEV_USB);
        if (lib->count <= 1 && lib->sd_mounted) games_scan(lib, DEV_SD);
    }

    covers_init();

    AppScreen screen = SCR_MAIN;
    AppScreen edit_return_scr = SCR_ONLINE;
    ViewMode  vmode  = (prefs.view_mode == VIEW_IPL_FLOW) ? VIEW_IPL_FLOW : VIEW_IPL_RING;
    FilterMode filt  = FILT_ALL;
    int sel_vidx     = 0;
    f32 cur_scroll   = 0.0f;
    u32 frame        = 0;
    int set_row      = 0;
    int set_scroll   = 0;
    int gopt_row     = 0;
    int gopt_scroll  = 0;
    int disc_sel     = 0;

    /* GameCube IPL spinning cube physics */
    f32 cube_ry      = 28.0f;
    f32 cube_rx      = 22.0f;
    f32 cube_vel_y   = 0.0f;
    char az_pop_ch   = '\0';
    int  az_pop_fr   = 0;

    /* Online / BBA Hub state */
    int  bba_list[32];
    int  bba_cnt      = collect_bba_games(lib, bba_list, 32);
    int  online_game  = 0;
    int  online_row   = 0;
    int  online_act   = 0;
    int  online_slot  = 1;
    char room_code[8] = "KART";
    bool online_auto_refreshed = false;

    /* On-screen Keyboard state */
    TextEditTarget edit_target = EDIT_NONE;
    char edit_buf[64] = "";
    int  edit_max     = 32;
    int  kb_idx       = 0;

    GameProfile edit_prof;
    profiles_defaults(&edit_prof);

    /* Built-in Gecko Cheat Manager state (heap-allocated once so stack stays tiny!) */
    CheatList *cheat_list = (CheatList *)calloc(1, sizeof(CheatList));
    int  cheat_sel        = 0;
    int  cheat_scroll     = 0;
    bool cheat_on_btns    = false;
    int  cheat_btn_idx    = 0;
    bool cheat_dl_was_run = false;

    /* On-Device USB Controller Mapper state */
    int          umap_mode     = 0; /* 0=idle/monitor, 1=baseline calib, 2=capturing step */
    int          umap_step     = 0;
    int          umap_calib_fr = 0;
    int          umap_btn_idx  = 0;
    bool         umap_wait_rel = false;
    bool         umap_has_map  = false;
    u8           umap_base[64];
    u8           umap_min[64];
    u8           umap_max[64];
    u8           umap_last_off = 0;
    UsbMapConfig umap_cfg;
    memset(umap_base, 0, sizeof(umap_base));
    memset(umap_min,  0, sizeof(umap_min));
    memset(umap_max,  0, sizeof(umap_max));
    memset(&umap_cfg, 0, sizeof(umap_cfg));

    /* 3D Case Inspect state */
    f32 insp_rot_y      = 0.0f;
    f32 insp_target_y   = 0.0f;
    f32 insp_rot_x      = 4.0f;
    f32 insp_disc_out   = 0.0f;
    bool insp_disc_show = true;
    f32 insp_disc_spin  = 0.0f;

    char err_msg[128]   = "";
    char toast_msg[96]  = "";
    int  toast_frames   = 0;

    rebuild_filter_view(lib, filt, &sel_vidx, &cur_scroll);

    if (ncfg.GamePath[0] != '\0') {
        for (int i = 0; i < s_view_cnt; i++) {
            const GameEntry *g = &lib->items[s_view_idx[i]];
            if (strcmp(g->nin_path, ncfg.GamePath) == 0 ||
                (g->has_disc2 && strcmp(g->nin_path_disc2, ncfg.GamePath) == 0)) {
                sel_vidx = i;
                cur_scroll = (f32)i;
                break;
            }
        }
    }

    while (1) {
        InputState in;
        read_inputs(&in, prefs.ir_enabled);
        if (in.home) break;
        frame++;
        if (toast_frames > 0) toast_frames--;
        if (az_pop_fr > 0) az_pop_fr--;

        /* Smooth kinetic GameCube IPL cube rotation */
        cube_ry += 0.55f + cube_vel_y;
        cube_vel_y *= 0.88f;
        if (fabsf(cube_vel_y) < 0.02f) cube_vel_y = 0.0f;
        if (cube_ry >= 360.0f) cube_ry -= 360.0f;
        if (cube_ry < 0.0f)    cube_ry += 360.0f;
        cube_rx = 20.0f + sinf((f32)frame * 0.018f) * 6.0f;

        CoverDlStatus dl;
        covers_get_dl_status(&dl);
        OnlineStatus ost;
        online_get_status(&ost);

        /* ============================================================== */
        /* 1. MAIN GAMECUBE IPL SCREEN (ORBITING RING / MINIMAL IPL FLOW) */
        /* ============================================================== */
        if (screen == SCR_MAIN) {
            int prev_sel = sel_vidx;
            bool consumed_a = false;

            f32 tx = SAFE_X, ty = SAFE_Y, tw = SAFE_W;

            /* Top-Right clickable IPL chips: [FILTER] and [VIEW] (enlarged for 480i CRT) */
            f32 chip_view_x = tx + tw - 126.0f;
            f32 chip_filt_x = chip_view_x - 104.0f;
            if (in.ir_valid && in.a) {
                if (pt_in(in.ir_x, in.ir_y, chip_view_x, ty, 126, 28)) {
                    vmode = (vmode == VIEW_IPL_RING) ? VIEW_IPL_FLOW : VIEW_IPL_RING;
                    prefs.view_mode = (int)vmode;
                    prefs_save(&prefs);
                    cube_vel_y = 9.0f;
                    sound_play(SFX_FLIP);
                    snprintf(toast_msg, sizeof(toast_msg), "View: %s",
                             (vmode == VIEW_IPL_RING) ? "GameCube IPL Orbit Ring" : "GameCube IPL Cover Flow");
                    toast_frames = 85;
                    consumed_a = true;
                } else if (pt_in(in.ir_x, in.ir_y, chip_filt_x, ty, 98, 28)) {
                    filt = (FilterMode)((filt + 1) % FILT_COUNT);
                    rebuild_filter_view(lib, filt, &sel_vidx, &cur_scroll);
                    cube_vel_y = -6.0f;
                    sound_play(SFX_SELECT);
                    snprintf(toast_msg, sizeof(toast_msg), "Filter: %s (%d)", FILT_LABELS[filt], s_view_cnt);
                    toast_frames = 80;
                    consumed_a = true;
                }
            }

            /* In IPL Ring mode: 4-way IPL orbital navigation buttons around the cube are also IR-clickable! */
            if (vmode == VIEW_IPL_RING && in.ir_valid && in.a && !consumed_a) {
                /* Left: ONLINE */
                if (pt_in(in.ir_x, in.ir_y, tx, 184, 104, 30)) {
                    bba_cnt = collect_bba_games(lib, bba_list, 32);
                    if (s_view_cnt > 0 && lib->items[s_view_idx[sel_vidx]].bba_mode > 0) {
                        for (int k = 0; k < bba_cnt; k++) {
                            if (bba_list[k] == s_view_idx[sel_vidx]) { online_game = k; break; }
                        }
                    }
                    online_row = 0;
                    if (!online_auto_refreshed) { online_req_refresh(&prefs); online_auto_refreshed = true; }
                    sound_play(SFX_SELECT);
                    screen = SCR_ONLINE;
                    continue;
                }
                /* Right: 3D INSPECT */
                if (pt_in(in.ir_x, in.ir_y, tx + tw - 86, 186, 86, 26) && s_view_cnt > 0) {
                    const GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
                    covers_request_inspect(g);
                    insp_rot_y = 0.0f; insp_target_y = 180.0f; insp_rot_x = 4.0f;
                    insp_disc_out = 0.0f; insp_disc_show = true;
                    sound_play(SFX_FLIP);
                    screen = SCR_INSPECT;
                    continue;
                }
            }

            /* Wiimote IR edge-glide orbit scrolling */
            if (in.ir_valid && in.ir_y > 70.0f && in.ir_y < 360.0f && s_view_cnt > 1) {
                if (in.ir_x < 96.0f && (frame % 7) == 0 && sel_vidx > 0) {
                    sel_vidx--;
                } else if (in.ir_x > SCREEN_W - 96.0f && (frame % 7) == 0 && sel_vidx < s_view_cnt - 1) {
                    sel_vidx++;
                }
            }

            /* Standard D-Pad / Stick navigation (hold-repeat handled cleanly by dir_pulse) */
            if (in.left_down || in.right_down) {
                if (in.left_down  && sel_vidx > 0) sel_vidx--;
                if (in.right_down && sel_vidx < s_view_cnt - 1) sel_vidx++;
                err_msg[0] = '\0';
            }

            /* D-Pad Up / Down = A-Z Letter Jump with floating GameCube IPL letter callout! */
            if (in.up_down && s_view_cnt > 1) {
                char cur_l = games_first_letter(lib->items[s_view_idx[sel_vidx]].name);
                for (int i = sel_vidx - 1; i >= 0; i--) {
                    if (games_first_letter(lib->items[s_view_idx[i]].name) != cur_l) {
                        char prev_l = games_first_letter(lib->items[s_view_idx[i]].name);
                        while (i > 0 && games_first_letter(lib->items[s_view_idx[i - 1]].name) == prev_l) i--;
                        sel_vidx = i;
                        az_pop_ch = prev_l;
                        az_pop_fr = 55;
                        break;
                    }
                }
            } else if (in.down_down && s_view_cnt > 1) {
                char cur_l = games_first_letter(lib->items[s_view_idx[sel_vidx]].name);
                for (int i = sel_vidx + 1; i < s_view_cnt; i++) {
                    if (games_first_letter(lib->items[s_view_idx[i]].name) != cur_l) {
                        sel_vidx = i;
                        az_pop_ch = games_first_letter(lib->items[s_view_idx[i]].name);
                        az_pop_fr = 55;
                        break;
                    }
                }
            }

            if (in.plus && s_view_cnt > 0) {
                const GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
                covers_request_inspect(g);
                insp_rot_y = 0.0f; insp_target_y = 180.0f; insp_rot_x = 4.0f;
                insp_disc_out = 0.0f; insp_disc_show = true;
                sound_play(SFX_FLIP);
                screen = SCR_INSPECT;
                continue;
            } else if (in.minus) {
                /* [-] / GC [L] = Toggle View: GameCube IPL Orbit Ring <-> IPL Cover Flow! */
                vmode = (vmode == VIEW_IPL_RING) ? VIEW_IPL_FLOW : VIEW_IPL_RING;
                prefs.view_mode = (int)vmode;
                prefs_save(&prefs);
                cube_vel_y = 9.0f;
                sound_play(SFX_FLIP);
                snprintf(toast_msg, sizeof(toast_msg), "View: %s",
                         (vmode == VIEW_IPL_RING) ? "GameCube IPL Orbit Ring" : "GameCube IPL Cover Flow");
                toast_frames = 85;
            } else if (in.one && s_view_cnt > 0) {
                profiles_load(lib->items[s_view_idx[sel_vidx]].id, &edit_prof);
                gopt_row = 0;
                sound_play(SFX_SELECT);
                screen = SCR_GAME_OPTS;
                continue;
            } else if (in.two) {
                bba_cnt = collect_bba_games(lib, bba_list, 32);
                if (s_view_cnt > 0 && lib->items[s_view_idx[sel_vidx]].bba_mode > 0) {
                    for (int k = 0; k < bba_cnt; k++) {
                        if (bba_list[k] == s_view_idx[sel_vidx]) { online_game = k; break; }
                    }
                }
                online_row = 0;
                if (!online_auto_refreshed) { online_req_refresh(&prefs); online_auto_refreshed = true; }
                sound_play(SFX_SELECT);
                screen = SCR_ONLINE;
                continue;
            } else if (in.b) {
                set_row = 0;
                sound_play(SFX_SELECT);
                screen = SCR_SETTINGS;
                continue;
            } else if (in.a && !consumed_a && s_view_cnt > 0) {
                const GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
                if (g->has_disc2) {
                    disc_sel = 0;
                    sound_play(SFX_SELECT);
                    screen = SCR_DISC_PICK;
                    continue;
                } else {
                    launch_game_now(&ncfg, &prefs, lib, s_view_idx[sel_vidx], NULL, false, false, NULL, err_msg, sizeof(err_msg));
                }
            }

            if (sel_vidx != prev_sel) {
                sound_play(SFX_SLIDE);
                cube_vel_y += (sel_vidx > prev_sel) ? 5.2f : -5.2f;
                if (cube_vel_y > 12.0f)  cube_vel_y = 12.0f;
                if (cube_vel_y < -12.0f) cube_vel_y = -12.0f;
            }

            cur_scroll += ((f32)sel_vidx - cur_scroll) * 0.22f;
            if (fabsf((f32)sel_vidx - cur_scroll) < 0.005f) cur_scroll = (f32)sel_vidx;
            if (s_view_cnt > 0) covers_update_focus(lib, s_view_idx, s_view_cnt, sel_vidx);

            /* ============================================================ */
            /* RENDER GAMECUBE IPL SCENE                                    */
            /* ============================================================ */
            gfx_begin_frame();
            gfx_ipl_backdrop(frame);

            if (vmode == VIEW_IPL_RING) {
                draw_ipl_orbit_ring(lib, cur_scroll, frame, cube_ry, cube_rx);
            } else {
                draw_ipl_coverflow(lib, cur_scroll, frame, cube_ry, cube_rx);
            }

            /* CRT-readable GameCube IPL Top Bar */
            gfx_text_shadow(tx, ty + 4, 1.42f, IPL_LAVENDER, "NINTENDOESN'T");
            char cnt_s[28];
            snprintf(cnt_s, sizeof(cnt_s), "%02d/%02d", (s_view_cnt > 0) ? (sel_vidx + 1) : 0, s_view_cnt);
            gfx_text_shadow(tx + 158, ty + 7, 1.10f, IPL_SILVER, cnt_s);
            const char *upn = usbpad_name();
            if (upn) {
                char ubadge[32];
                snprintf(ubadge, sizeof(ubadge), "USB:%s", upn);
                gfx_text_shadow(tx + 216, ty + 7, 1.00f, IPL_CYAN, ubadge);
            }

            /* Top-right Filter & View chips (bigger text for 480i CRT) */
            bool hov_filt = in.ir_valid && pt_in(in.ir_x, in.ir_y, chip_filt_x, ty, 98, 28);
            bool hov_view = in.ir_valid && pt_in(in.ir_x, in.ir_y, chip_view_x, ty, 126, 28);
            gfx_ipl_button(chip_filt_x, ty, 98, 28, 9.0f, filt != FILT_ALL, hov_filt, false);
            char flbl[20];
            snprintf(flbl, sizeof(flbl), "%s", FILT_LABELS[filt]);
            gfx_text_center(chip_filt_x + 49, ty + 8, 1.05f, (filt != FILT_ALL) ? IPL_CYAN : IPL_WHITE, flbl);

            gfx_ipl_button(chip_view_x, ty, 126, 28, 9.0f, false, hov_view, false);
            gfx_text_center(chip_view_x + 63, ty + 8, 1.05f, IPL_LAVENDER,
                            (vmode == VIEW_IPL_RING) ? "[-] RING" : "[-] FLOW");

            /* Floating IPL A-Z Letter Callout (appears briefly on Up/Down jump!) */
            if (az_pop_fr > 0 && az_pop_ch != '\0') {
                char lpop[8];
                snprintf(lpop, sizeof(lpop), "[ %c ]", az_pop_ch);
                gfx_ipl_panel(280, 62, 80, 38, 10.0f);
                gfx_text_center(320, 72, 1.65f, IPL_CYAN, lpop);
            }

            /* Big, clear IPL Orbit side chips in Ring Mode */
            if (vmode == VIEW_IPL_RING) {
                bool hov_onl = in.ir_valid && pt_in(in.ir_x, in.ir_y, tx, 184, 104, 30);
                bool hov_3d  = in.ir_valid && pt_in(in.ir_x, in.ir_y, tx + tw - 104, 184, 104, 30);
                gfx_ipl_button(tx, 184, 104, 30, 9.0f, false, hov_onl, false);
                gfx_text_center(tx + 52, 193, 1.05f, IPL_CYAN, "2 ONLINE");
                gfx_ipl_button(tx + tw - 104, 184, 104, 30, 9.0f, false, hov_3d, false);
                gfx_text_center(tx + tw - 52, 193, 1.05f, IPL_LAVENDER, "+ 3D BOX");
            }

            /* Transient Status / Cover DL / Error / Toast Pill */
            if (dl.running || dl.status_msg[0]) {
                gfx_ipl_panel(tx + 24, ty + 34, tw - 48, 26, 8.0f);
                gfx_text_clipped(tx + 34, ty + 41, tw - 68, 1.05f, IPL_CYAN, dl.status_msg);
            } else if (err_msg[0]) {
                gfx_wii_rounded_rect(tx + 16, ty + 34, tw - 32, 28, 8.0f, RGBA(120, 24, 36, 245), RGBA(78, 14, 24, 245));
                gfx_wii_rounded_outline(tx + 16, ty + 34, tw - 32, 28, 8.0f, 1.5f, IPL_RED);
                gfx_text_clipped(tx + 26, ty + 42, tw - 52, 1.05f, IPL_WHITE, err_msg);
            } else if (toast_frames > 0) {
                gfx_ipl_panel(tx + 64, ty + 34, tw - 128, 26, 8.0f);
                gfx_text_center(320, ty + 41, 1.05f, IPL_GREEN, toast_msg);
            }

            /* High-Contrast GameCube IPL Bottom Title Plate */
            f32 by = SAFE_Y + SAFE_H - 90.0f;
            gfx_ipl_panel(tx, by, tw, 58, 12.0f);

            if (s_view_cnt > 0) {
                const GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
                char title[84];
                snprintf(title, sizeof(title), "%s%s", g->is_favorite ? "* " : "", g->name);
                f32 sc = (gfx_text_width(1.50f, title) <= tw - 28) ? 1.50f : 1.22f;
                f32 ttw = gfx_text_width(sc, title);
                f32 ttx = (ttw < tw - 24) ? (tx + (tw - ttw) * 0.5f) : (tx + 12.0f);
                gfx_text_clipped(ttx, by + 9, tw - 24, sc,
                                 g->is_favorite ? IPL_AMBER : IPL_WHITE, title);

                char meta[120];
                snprintf(meta, sizeof(meta), "%.6s | %s | %s%s%s%s%s%s",
                         g->id, games_region_str(g->region), games_format_str(g->fmt),
                         (g->bba_mode == 1) ? " | BBA LAN" : ((g->bba_mode == 2) ? " | BBA NET" : ""),
                         g->has_disc2   ? " | 2-DISC" : "",
                         g->has_save    ? " | MEM"    : "",
                         g->has_cheat   ? " | GCT"    : "",
                         g->has_profile ? " | PROF"   : "");
                gfx_text_center(320, by + 35, 1.05f,
                                (g->bba_mode > 0) ? IPL_CYAN : IPL_SILVER, meta);
            } else {
                gfx_text_center(320, by + 20, 1.20f, IPL_AMBER, "NO GAMES IN FILTER (Press B -> Options)");
            }

            /* Color-coded CRT-readable Button Legend Bar */
            f32 cy = SAFE_Y + SAFE_H - 22.0f;
            f32 hx = tx + 6.0f;
            hx += gfx_btn_hint(hx, cy, 1.02f, "A", "PLAY",    RGBA(42, 168, 92, 245))  + 14.0f;
            hx += gfx_btn_hint(hx, cy, 1.02f, "B", "OPTIONS", RGBA(196, 54, 68, 245))  + 14.0f;
            hx += gfx_btn_hint(hx, cy, 1.02f, "1", "GAME",    RGBA(44, 152, 206, 245)) + 14.0f;
            hx += gfx_btn_hint(hx, cy, 1.02f, "2", "ONLINE",  RGBA(126, 98, 224, 245)) + 14.0f;
            gfx_btn_hint(hx, cy, 1.02f, "-", "VIEW", RGBA(88, 94, 148, 245));

            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 2. INTERACTIVE 360-DEGREE 3D CASE INSPECT + MINI-DISC          */
        /* ============================================================== */
        if (screen == SCR_INSPECT) {
            const GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
            if (in.b || in.one) {
                sound_play(SFX_BACK);
                screen = SCR_MAIN;
                continue;
            }
            if (in.a) {
                insp_target_y = (fmodf(fabsf(insp_target_y), 360.0f) < 90.0f) ? 180.0f : 0.0f;
                sound_play(SFX_FLIP);
            }
            if (in.two) {
                insp_disc_show = !insp_disc_show;
                sound_play(SFX_SLIDE);
            }
            if (in.plus) {
                if (g->has_disc2) { disc_sel = 0; screen = SCR_DISC_PICK; sound_play(SFX_SELECT); }
                else launch_game_now(&ncfg, &prefs, lib, s_view_idx[sel_vidx], NULL, false, false, NULL, err_msg, sizeof(err_msg));
                continue;
            }

            if (in.left_held)  insp_target_y -= 3.2f;
            if (in.right_held) insp_target_y += 3.2f;
            if (in.accel_roll != 0.0f) insp_target_y += in.accel_roll * 2.4f;
            if (in.up_held   && insp_rot_x > -24.0f) insp_rot_x -= 1.6f;
            if (in.down_held && insp_rot_x <  24.0f) insp_rot_x += 1.6f;

            insp_rot_y += (insp_target_y - insp_rot_y) * 0.16f;
            f32 disc_tgt = insp_disc_show ? 1.0f : 0.0f;
            insp_disc_out += (disc_tgt - insp_disc_out) * 0.14f;
            insp_disc_spin += 1.1f;
            if (insp_disc_spin >= 360.0f) insp_disc_spin -= 360.0f;

            GXTexObj *front_tex = covers_get_tex(g, frame);
            GXTexObj *full_tex = NULL, *disc_tex = NULL;
            InspectArtStatus ist;
            covers_get_inspect_tex(g->id, &full_tex, &disc_tex, &ist);

            gfx_begin_frame();
            gfx_ipl_backdrop(frame);

            f32 shift_x = -insp_disc_out * 0.34f;
            gfx_draw_3d_case_inspect(shift_x, 0.12f, -3.55f, insp_rot_y, insp_rot_x, 1.08f,
                                     front_tex, full_tex, disc_tex, insp_disc_out, insp_disc_spin,
                                     RGBA(102, 84, 214, 255));

            f32 tx = SAFE_X, ty = SAFE_Y, tw = SAFE_W;
            gfx_ipl_panel(tx, ty, tw, 28, 10.0f);
            gfx_text_shadow(tx + 12, ty + 10, 1.05f, IPL_LAVENDER, "3D CASE INSPECT");
            gfx_text_clipped(tx + 168, ty + 10, tw - 180, 0.95f, IPL_CYAN,
                             ist.status_msg[0] ? ist.status_msg : g->name);

            f32 by = SAFE_Y + SAFE_H - 76;
            gfx_ipl_panel(tx, by, tw, 52, 10.0f);
            gfx_text_center(320, by + 10, 1.2f, IPL_WHITE, g->name);
            char det[120];
            snprintf(det, sizeof(det), "ID:%.6s | %s | %s | Discs:%d | Save:%s | BBA:%s | Plays:%u",
                     g->id, games_region_str(g->region), games_format_str(g->fmt),
                     g->has_disc2 ? 2 : 1,
                     g->has_save ? "YES" : "NO",
                     (g->bba_mode == 1) ? "LAN" : ((g->bba_mode == 2) ? "NET" : "NO"),
                     (unsigned)g->play_count);
            gfx_text_center(320, by + 32, 0.92f, IPL_SILVER, det);

            f32 cy = SAFE_Y + SAFE_H - 18;
            gfx_text_center(320, cy + 4, 0.92f, IPL_MUTED,
                            "[A]Flip180 [</>/Tilt]Spin [2]Disc [+]Play [B]Back");

            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 3. MULTI-DISC PICKER MODAL                                     */
        /* ============================================================== */
        if (screen == SCR_DISC_PICK) {
            const GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
            if (in.up_down || in.left_down)    { disc_sel = (disc_sel + 2) % 3; sound_play(SFX_SLIDE); }
            if (in.down_down || in.right_down) { disc_sel = (disc_sel + 1) % 3; sound_play(SFX_SLIDE); }
            if (in.b) { sound_play(SFX_BACK); screen = SCR_MAIN; continue; }

            f32 px = 148, py = 132, pw = 344, ph = 216;
            if (in.ir_valid) {
                for (int i = 0; i < 3; i++) {
                    if (pt_in(in.ir_x, in.ir_y, px + 24, py + 78 + i * 40, pw - 48, 34)) disc_sel = i;
                }
            }

            if (in.a) {
                if (disc_sel == 0) launch_game_now(&ncfg, &prefs, lib, s_view_idx[sel_vidx], NULL, false, false, NULL, err_msg, sizeof(err_msg));
                else if (disc_sel == 1) launch_game_now(&ncfg, &prefs, lib, s_view_idx[sel_vidx], g->nin_path_disc2, false, false, NULL, err_msg, sizeof(err_msg));
                screen = SCR_MAIN;
                continue;
            }

            gfx_begin_frame();
            gfx_ipl_backdrop(frame);
            if (vmode == VIEW_IPL_RING) draw_ipl_orbit_ring(lib, cur_scroll, frame, cube_ry, cube_rx);
            else draw_ipl_coverflow(lib, cur_scroll, frame, cube_ry, cube_rx);
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(4, 3, 14, 155));

            gfx_ipl_panel(px, py, pw, ph, 14.0f);
            gfx_wii_rounded_rect(px + 2, py + 2, pw - 4, 34, 12.0f, IPL_INDIGO_HI, IPL_INDIGO_LO);
            gfx_text_center(320, py + 13, 1.3f, IPL_WHITE, "SELECT DISC");
            gfx_text_clipped(px + 18, py + 48, pw - 36, 1.0f, IPL_SILVER, g->name);

            const char *dlbls[3] = { "LAUNCH DISC 1", "LAUNCH DISC 2", "CANCEL" };
            for (int i = 0; i < 3; i++) {
                f32 ry = py + 78 + (f32)i * 40;
                bool sel = (i == disc_sel);
                gfx_ipl_button(px + 24, ry, pw - 48, 34, 10.0f, sel, sel, sel && i < 2);
                gfx_text_center(320, ry + 12, 1.1f, sel ? IPL_WHITE : IPL_SILVER, dlbls[i]);
            }
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 4. PER-GAME PROFILE, BBA, SAVE BACKUP & CHEAT MANAGER          */
        /* ============================================================== */
        if (screen == SCR_GAME_OPTS) {
            GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
            const int GOPT_ROWS = 15;
            const int GOPT_VIS  = 8;

            if (in.up_down)   { gopt_row = (gopt_row + GOPT_ROWS - 1) % GOPT_ROWS; sound_play(SFX_SLIDE); }
            if (in.down_down) { gopt_row = (gopt_row + 1) % GOPT_ROWS; sound_play(SFX_SLIDE); }

            if (gopt_row < gopt_scroll) gopt_scroll = gopt_row;
            if (gopt_row >= gopt_scroll + GOPT_VIS) gopt_scroll = gopt_row - GOPT_VIS + 1;

            f32 px = 42, py = 20, pw = 556, ph = 440;
            f32 ry0 = py + 52;
            bool ir_click = false;
            if (in.ir_valid) {
                for (int vi = 0; vi < GOPT_VIS; vi++) {
                    int r = gopt_scroll + vi;
                    if (r >= GOPT_ROWS) break;
                    if (pt_in(in.ir_x, in.ir_y, px + 14, ry0 + (f32)vi * 41.0f, pw - 36, 36.0f)) {
                        gopt_row = r;
                        if (in.a) ir_click = true;
                    }
                }
            }

            int dir = 0;
            if (in.right_down || in.a || ir_click) dir = 1;
            else if (in.left_down) dir = -1;

            if (dir != 0) {
                sound_play(SFX_SELECT);
                switch (gopt_row) {
                    case 0: profiles_toggle_favorite(lib, s_view_idx[sel_vidx]); break;
                    case 1: edit_prof.video_mode    = ((edit_prof.video_mode + 1 + dir + 5) % 5) - 1; break;
                    case 2: edit_prof.deflicker     = ((edit_prof.deflicker + 1 + dir + 3) % 3) - 1; break;
                    case 3: edit_prof.video_scale   = next_width_val(edit_prof.video_scale, true, dir); break;
                    case 4: edit_prof.widescreen    = ((edit_prof.widescreen + 1 + dir + 3) % 3) - 1; break;
                    case 5: edit_prof.skip_ipl      = ((edit_prof.skip_ipl + 1 + dir + 3) % 3) - 1; break;
                    case 6: edit_prof.native_si     = ((edit_prof.native_si + 1 + dir + 3) % 3) - 1; break;
                    case 7: edit_prof.memcard_emu   = ((edit_prof.memcard_emu + 1 + dir + 3) % 3) - 1; break;
                    case 8: edit_prof.memcard_multi = ((edit_prof.memcard_multi + 1 + dir + 3) % 3) - 1; break;
                    case 9: edit_prof.bba_emu       = ((edit_prof.bba_emu + 1 + dir + 3) % 3) - 1; break;
                    case 10: edit_prof.bba_profile  = ((edit_prof.bba_profile + 1 + dir + 4) % 4) - 1; break;
                    case 11: edit_prof.cheats       = ((edit_prof.cheats + 1 + dir + 3) % 3) - 1; break;
                    case 12:
                        if ((in.a || ir_click) && cheat_list) {
                            cheats_load(g, cheat_list);
                            cheat_sel = 0;
                            cheat_scroll = 0;
                            cheat_on_btns = (cheat_list->count == 0);
                            cheat_btn_idx = 0;
                            cheat_dl_was_run = false;
                            screen = SCR_CHEATS;
                            continue;
                        }
                        break;
                    case 13:
                        if (in.a || ir_click) {
                            if (online_has_builtin_cheat(g->id)) {
                                if (online_install_bba_cheat(g, toast_msg, sizeof(toast_msg))) {
                                    g->has_cheat = true;
                                    edit_prof.cheats = OVR_ON;
                                }
                            } else {
                                profiles_backup_save(g, toast_msg, sizeof(toast_msg));
                            }
                            toast_frames = 150;
                        }
                        break;
                    case 14:
                        if (in.a || ir_click) {
                            profiles_defaults(&edit_prof);
                            profiles_delete(g->id);
                            g->has_profile = false;
                            snprintf(toast_msg, sizeof(toast_msg), "Reset %.6s to Global Defaults", g->id);
                            toast_frames = 110;
                        }
                        break;
                }
            }

            if (in.b || in.one) {
                profiles_save(g->id, &edit_prof);
                g->has_profile = !profiles_is_default(&edit_prof);
                sound_play(SFX_BACK);
                if (filt == FILT_FAV) rebuild_filter_view(lib, filt, &sel_vidx, &cur_scroll);
                screen = SCR_MAIN;
                continue;
            }

            gfx_begin_frame();
            gfx_ipl_backdrop(frame);
            if (vmode == VIEW_IPL_RING) draw_ipl_orbit_ring(lib, cur_scroll, frame, cube_ry, cube_rx);
            else draw_ipl_coverflow(lib, cur_scroll, frame, cube_ry, cube_rx);
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(4, 3, 14, 155));

            gfx_ipl_panel(px, py, pw, ph, 12.0f);
            gfx_wii_rounded_rect(px + 2, py + 2, pw - 4, 40, 10.0f, IPL_INDIGO_HI, IPL_INDIGO_LO);

            char hdr[84];
            snprintf(hdr, sizeof(hdr), "GAME: %.26s", g->name);
            gfx_text_clipped(px + 16, py + 13, pw - 110, 1.25f, IPL_WHITE, hdr);
            char gcnt[20];
            snprintf(gcnt, sizeof(gcnt), "%d / %d", gopt_row + 1, GOPT_ROWS);
            gfx_text_shadow(px + pw - gfx_text_width(1.05f, gcnt) - 16, py + 15, 1.05f, IPL_CYAN, gcnt);

            char cheat_lbl[40], action_lbl[48], ipl_lbl[40];
            snprintf(cheat_lbl, sizeof(cheat_lbl), "CHEATS (%s)", g->has_cheat ? "GCT OK" : "NONE");
            if (online_has_builtin_cheat(g->id)) {
                snprintf(action_lbl, sizeof(action_lbl), "INSTALL BBA CHEAT");
            } else {
                snprintf(action_lbl, sizeof(action_lbl), "BACKUP SAVE (%s)", g->has_save ? "OK" : "NONE");
            }
            snprintf(ipl_lbl, sizeof(ipl_lbl), "GC BIOS (%s)", lib->has_ipl_bios ? "OK" : "NONE");

            const char *glabels[15] = {
                "FAVORITE GAME",
                "VIDEO MODE",
                "CRT SHARP MODE",
                "VIDEO WIDTH",
                "WIDESCREEN 16:9",
                ipl_lbl,
                "NATIVE GC PORTS",
                "MEMCARD EMU",
                "MEMCARD MULTI",
                "BBA ONLINE EMU",
                "WII NET PROFILE",
                cheat_lbl,
                "MANAGE CHEATS",
                action_lbl,
                "RESET TO GLOBAL"
            };

            for (int vi = 0; vi < GOPT_VIS; vi++) {
                int r = gopt_scroll + vi;
                if (r >= GOPT_ROWS) break;
                f32 ry = ry0 + (f32)vi * 41.0f;
                bool sel = (r == gopt_row);
                gfx_ipl_button(px + 14, ry, pw - 36, 36.0f, 9.0f, sel, sel, sel && (r == 12 || r == 13));
                gfx_text_clipped(px + 26, ry + 11, pw - 170, 1.12f, sel ? IPL_WHITE : IPL_SILVER, glabels[r]);

                const char *val = "";
                bool custom = false;
                if (r == 0)       { val = g->is_favorite ? "* YES" : "NO"; custom = g->is_favorite; }
                else if (r == 1)  { val = vovr_label(edit_prof.video_mode); custom = (edit_prof.video_mode != VOVR_GLOBAL); }
                else if (r == 2)  { val = tri_label(edit_prof.deflicker, "SHARP ON", "OFF"); custom = (edit_prof.deflicker != OVR_GLOBAL); }
                else if (r == 3)  { val = width_label(edit_prof.video_scale); custom = (edit_prof.video_scale >= 0); }
                else if (r == 4)  { val = tri_label(edit_prof.widescreen, "ON", "OFF"); custom = (edit_prof.widescreen != OVR_GLOBAL); }
                else if (r == 5)  { val = tri_label(edit_prof.skip_ipl, "SKIP", "INTRO"); custom = (edit_prof.skip_ipl != OVR_GLOBAL); }
                else if (r == 6)  { val = tri_label(edit_prof.native_si, "ON", "OFF"); custom = (edit_prof.native_si != OVR_GLOBAL); }
                else if (r == 7)  { val = tri_label(edit_prof.memcard_emu, "ON", "OFF"); custom = (edit_prof.memcard_emu != OVR_GLOBAL); }
                else if (r == 8)  { val = tri_label(edit_prof.memcard_multi, "ON", "OFF"); custom = (edit_prof.memcard_multi != OVR_GLOBAL); }
                else if (r == 9)  { val = tri_label(edit_prof.bba_emu, "ON", "OFF"); custom = (edit_prof.bba_emu != OVR_GLOBAL); }
                else if (r == 10) { val = net_prof_label(edit_prof.bba_profile, true); custom = (edit_prof.bba_profile >= 0); }
                else if (r == 11) { val = tri_label(edit_prof.cheats, "ON", "OFF"); custom = (edit_prof.cheats != OVR_GLOBAL); }
                else if (r == 12) { val = "OPEN >"; custom = true; }
                else if (r == 13 && !online_has_builtin_cheat(g->id) && g->has_save) {
                    static char sb[24];
                    snprintf(sb, sizeof(sb), "%u KB", (unsigned)g->save_kb);
                    val = sb; custom = true;
                }

                if (val[0]) {
                    f32 vw = gfx_text_width(1.12f, val);
                    gfx_text_shadow(px + pw - vw - 32, ry + 11, 1.12f,
                                    custom ? IPL_GREEN : IPL_MUTED, val);
                }
            }

            f32 sbh = (f32)GOPT_VIS * 41.0f - 5.0f;
            gfx_fill_rect(px + pw - 16, ry0, 6, sbh, RGBA(30, 26, 72, 200));
            f32 thumb_h = sbh * ((f32)GOPT_VIS / (f32)GOPT_ROWS);
            f32 thumb_y = ry0 + (sbh - thumb_h) * ((f32)gopt_scroll / (f32)(GOPT_ROWS - GOPT_VIS));
            gfx_fill_rect(px + pw - 16, thumb_y, 6, thumb_h, IPL_CYAN);

            if (toast_frames > 0) {
                gfx_text_center(320, py + ph - 48, 1.05f, IPL_GREEN, toast_msg);
            }
            {
                f32 fx = px + 26.0f, fy = py + ph - 26.0f;
                fx += gfx_btn_hint(fx, fy, 1.02f, "U/D", "SCROLL", RGBA(88, 94, 148, 245)) + 18.0f;
                fx += gfx_btn_hint(fx, fy, 1.02f, "A",   "CHANGE", RGBA(42, 168, 92, 245)) + 18.0f;
                gfx_btn_hint(fx, fy, 1.02f, "B", "SAVE & BACK", RGBA(196, 54, 68, 245));
            }
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 5. GAMECUBE IPL GLOBAL OPTIONS                                 */
        /* ============================================================== */
        if (screen == SCR_SETTINGS) {
            const int NUM_ROWS = 17;
            const int SET_VIS  = 8;
            if (in.up_down)   { set_row = (set_row + NUM_ROWS - 1) % NUM_ROWS; sound_play(SFX_SLIDE); }
            if (in.down_down) { set_row = (set_row + 1) % NUM_ROWS; sound_play(SFX_SLIDE); }

            if (set_row < set_scroll) set_scroll = set_row;
            if (set_row >= set_scroll + SET_VIS) set_scroll = set_row - SET_VIS + 1;

            f32 px = 42, py = 20, pw = 556, ph = 440;
            f32 ry0 = py + 52;
            bool ir_click = false;
            if (in.ir_valid) {
                for (int vi = 0; vi < SET_VIS; vi++) {
                    int r = set_scroll + vi;
                    if (r >= NUM_ROWS) break;
                    if (pt_in(in.ir_x, in.ir_y, px + 14, ry0 + (f32)vi * 41.0f, pw - 36, 36.0f)) {
                        set_row = r;
                        if (in.a) ir_click = true;
                    }
                }
            }

            bool toggle = (in.a || ir_click || in.left_down || in.right_down);
            int dir = in.left_down ? -1 : 1;
            if (toggle) {
                sound_play(SFX_SELECT);
                switch (set_row) {
                    case 0:
                        vmode = (vmode == VIEW_IPL_RING) ? VIEW_IPL_FLOW : VIEW_IPL_RING;
                        prefs.view_mode = (int)vmode;
                        prefs_save(&prefs);
                        break;
                    case 1:
                        filt = (FilterMode)((filt + dir + FILT_COUNT) % FILT_COUNT);
                        rebuild_filter_view(lib, filt, &sel_vidx, &cur_scroll);
                        break;
                    case 2: {
                        StorageDev next = (lib->active_dev == DEV_SD) ? DEV_USB : DEV_SD;
                        games_scan(lib, next);
                        covers_clear_cache();
                        rebuild_filter_view(lib, filt, &sel_vidx, &cur_scroll);
                        if (next == DEV_USB) ncfg.Config |= NIN_CFG_USB;
                        else                 ncfg.Config &= ~NIN_CFG_USB;
                        break;
                    }
                    case 3: ncfg.Config ^= NIN_CFG_MEMCARDEMU; break;
                    case 4: ncfg.Config ^= NIN_CFG_MC_MULTI; break;
                    case 5: ncfg.MemCardBlocks = (u8)((ncfg.MemCardBlocks + (dir < 0 ? 5 : 1)) % 6); break;
                    case 6: ncfg.VideoMode ^= NIN_VID_FORCE_DF; break;
                    case 7: ncfg.VideoScale = (signed char)next_width_val(ncfg.VideoScale, false, dir); break;
                    case 8: ncfg.Config ^= NIN_CFG_FORCE_WIDE; break;
                    case 9: ncfg.Config ^= NIN_CFG_SKIP_IPL; break;
                    case 10: ncfg.Config ^= NIN_CFG_CHEATS; break;
                    case 11: ncfg.Config ^= NIN_CFG_BBA_EMU; break;
                    case 12:
                        prefs.exit_target = (prefs.exit_target + (dir < 0 ? 2 : 1)) % 3;
                        prefs_save(&prefs);
                        break;
                    case 13:
                        ncfg.MaxPads = (ncfg.MaxPads + (dir < 0 ? 4 : 1)) % 5;
                        break;
                    case 14:
                        if (in.a || ir_click) {
                            covers_start_download_all(lib);
                            nincfg_save(&ncfg, lib->active_dev == DEV_USB);
                            screen = SCR_MAIN;
                            continue;
                        }
                        break;
                    case 15:
                        if (in.a || ir_click) {
                            profiles_backup_all_saves(lib->active_dev == DEV_USB, toast_msg, sizeof(toast_msg));
                            toast_frames = 150;
                        }
                        break;
                    case 16:
                        if (in.a || ir_click) {
                            umap_mode = 0;
                            umap_step = 0;
                            umap_btn_idx = 0;
                            umap_wait_rel = false;
                            umap_has_map = false;
                            screen = SCR_USBMAP;
                            continue;
                        }
                        break;
                }
            }

            if (in.b) {
                nincfg_save(&ncfg, lib->active_dev == DEV_USB);
                prefs_save(&prefs);
                sound_play(SFX_BACK);
                screen = SCR_MAIN;
                continue;
            }

            gfx_begin_frame();
            gfx_ipl_backdrop(frame);
            if (vmode == VIEW_IPL_RING) draw_ipl_orbit_ring(lib, cur_scroll, frame, cube_ry, cube_rx);
            else draw_ipl_coverflow(lib, cur_scroll, frame, cube_ry, cube_rx);
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(4, 3, 14, 155));

            gfx_ipl_panel(px, py, pw, ph, 12.0f);
            gfx_wii_rounded_rect(px + 2, py + 2, pw - 4, 40, 10.0f, IPL_INDIGO_HI, IPL_INDIGO_LO);
            gfx_text_shadow(px + 18, py + 13, 1.30f, IPL_WHITE, "GAMECUBE IPL OPTIONS");
            char scnt[20];
            snprintf(scnt, sizeof(scnt), "%d / %d", set_row + 1, NUM_ROWS);
            gfx_text_shadow(px + pw - gfx_text_width(1.05f, scnt) - 18, py + 15, 1.05f, IPL_CYAN, scnt);

            char ipl_row[48];
            snprintf(ipl_row, sizeof(ipl_row), "GC BIOS INTRO (%s)",
                     lib->has_ipl_bios ? "OK" : "NONE");

            const char *labels[17] = {
                "DISPLAY LAYOUT",
                "LIBRARY FILTER",
                "STORAGE DEVICE",
                "MEMCARD EMU",
                "MEMCARD MULTI",
                "MEMCARD SIZE",
                "CRT SHARP MODE",
                "VIDEO WIDTH",
                "WIDESCREEN 16:9",
                ipl_row,
                "GECKO CHEATS",
                "BBA ONLINE EMU",
                "EXIT TARGET",
                "CONTROLLER ORDER",
                "DOWNLOAD COVERS",
                "BACKUP ALL SAVES",
                "USB PAD MAPPER"
            };

            for (int vi = 0; vi < SET_VIS; vi++) {
                int r = set_scroll + vi;
                if (r >= NUM_ROWS) break;
                f32 ry = ry0 + (f32)vi * 41.0f;
                bool sel = (r == set_row);
                bool is_btn = (r >= 14);
                gfx_ipl_button(px + 14, ry, pw - 36, 36.0f, 9.0f, sel, sel, sel && is_btn);
                gfx_text_shadow(px + 26, ry + 11, 1.14f, sel ? IPL_WHITE : IPL_SILVER, labels[r]);

                if (r < 14) {
                    const char *val = "OFF";
                    bool is_on = false;
                    if (r == 0)       { val = (vmode == VIEW_IPL_RING) ? "IPL RING" : "IPL FLOW"; is_on = true; }
                    else if (r == 1)  { val = FILT_LABELS[filt]; is_on = (filt != FILT_ALL); }
                    else if (r == 2)  { val = (lib->active_dev == DEV_USB) ? "USB DRIVE" : "SD CARD"; is_on = true; }
                    else if (r == 3)  { is_on = (ncfg.Config & NIN_CFG_MEMCARDEMU) != 0; val = is_on ? "ON" : "OFF"; }
                    else if (r == 4)  { is_on = (ncfg.Config & NIN_CFG_MC_MULTI) != 0;   val = is_on ? "ON" : "OFF"; }
                    else if (r == 5)  { is_on = true; val = mc_size_label(ncfg.MemCardBlocks); }
                    else if (r == 6)  { is_on = (ncfg.VideoMode & NIN_VID_FORCE_DF) != 0; val = is_on ? "SHARP ON" : "OFF"; }
                    else if (r == 7)  { is_on = (ncfg.VideoScale > 0); val = width_label(ncfg.VideoScale); }
                    else if (r == 8)  { is_on = (ncfg.Config & NIN_CFG_FORCE_WIDE) != 0; val = is_on ? "ON" : "OFF"; }
                    else if (r == 9)  { is_on = (ncfg.Config & NIN_CFG_SKIP_IPL) == 0;   val = is_on ? "PLAY" : "SKIP"; }
                    else if (r == 10) { is_on = (ncfg.Config & NIN_CFG_CHEATS) != 0;     val = is_on ? "ON" : "OFF"; }
                    else if (r == 11) { is_on = (ncfg.Config & NIN_CFG_BBA_EMU) != 0;    val = is_on ? "ON" : "OFF"; }
                    else if (r == 12) { is_on = (prefs.exit_target != EXIT_HBC); val = exit_target_label(prefs.exit_target); }
                    else if (r == 13) { is_on = (ncfg.MaxPads < 4); val = pad_order_label(ncfg.MaxPads); }

                    f32 vw = gfx_text_width(1.14f, val);
                    gfx_text_shadow(px + pw - vw - 32, ry + 11, 1.14f,
                                    is_on ? IPL_GREEN : IPL_MUTED, val);
                } else if (r == 16) {
                    const char *un = usbpad_name();
                    const char *val = un ? un : "OPEN >";
                    f32 vw = gfx_text_width(1.14f, val);
                    gfx_text_shadow(px + pw - vw - 32, ry + 11, 1.14f,
                                    un ? IPL_CYAN : IPL_MUTED, val);
                } else {
                    const char *val = "RUN >";
                    f32 vw = gfx_text_width(1.14f, val);
                    gfx_text_shadow(px + pw - vw - 32, ry + 11, 1.14f, IPL_CYAN, val);
                }
            }

            f32 sbh = (f32)SET_VIS * 41.0f - 5.0f;
            gfx_fill_rect(px + pw - 16, ry0, 6, sbh, RGBA(30, 26, 72, 200));
            f32 thumb_h = sbh * ((f32)SET_VIS / (f32)NUM_ROWS);
            f32 thumb_y = ry0 + (sbh - thumb_h) * ((f32)set_scroll / (f32)(NUM_ROWS - SET_VIS));
            gfx_fill_rect(px + pw - 16, thumb_y, 6, thumb_h, IPL_CYAN);

            if (toast_frames > 0) {
                gfx_text_center(320, py + ph - 48, 1.05f, IPL_GREEN, toast_msg);
            }
            {
                f32 fx = px + 26.0f, fy = py + ph - 26.0f;
                fx += gfx_btn_hint(fx, fy, 1.02f, "U/D", "SCROLL", RGBA(88, 94, 148, 245)) + 18.0f;
                fx += gfx_btn_hint(fx, fy, 1.02f, "A",   "CHANGE", RGBA(42, 168, 92, 245)) + 18.0f;
                gfx_btn_hint(fx, fy, 1.02f, "B", "SAVE & BACK", RGBA(196, 54, 68, 245));
            }
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 6. NINTENDOESN'T ONLINE / BBA MULTIPLAYER HUB (IPL DARK GLASS) */
        /* ============================================================== */
        if (screen == SCR_ONLINE) {
            if (in.b) {
                prefs_save(&prefs);
                sound_play(SFX_BACK);
                screen = SCR_MAIN;
                continue;
            }

            int max_rows = 5 + ((ost.room_count > 4) ? 4 : ost.room_count);
            if (online_row >= max_rows) online_row = max_rows - 1;
            if (in.up_down)   { online_row = (online_row + max_rows - 1) % max_rows; sound_play(SFX_SLIDE); }
            if (in.down_down) { online_row = (online_row + 1) % max_rows; sound_play(SFX_SLIDE); }

            f32 px = 46, py = 20, pw = 548, ph = 440;
            f32 ry0 = py + 58;
            bool ir_click = false;

            if (in.ir_valid) {
                for (int r = 0; r < 4; r++) {
                    if (pt_in(in.ir_x, in.ir_y, px + 16, ry0 + (f32)r * 32.0f, pw - 32, 28)) {
                        online_row = r;
                        if (in.a) ir_click = true;
                    }
                }
                f32 ay = ry0 + 4 * 32.0f + 4.0f;
                f32 aw = (pw - 32.0f - 16.0f) / 3.0f;
                for (int a = 0; a < 3; a++) {
                    if (pt_in(in.ir_x, in.ir_y, px + 16 + (f32)a * (aw + 8.0f), ay, aw, 30)) {
                        online_row = 4;
                        online_act = a;
                        if (in.a) ir_click = true;
                    }
                }
                f32 lry0 = ay + 54.0f;
                int shown = (ost.room_count > 4) ? 4 : ost.room_count;
                for (int k = 0; k < shown; k++) {
                    if (pt_in(in.ir_x, in.ir_y, px + 16, lry0 + (f32)k * 29.0f, pw - 32, 26)) {
                        online_row = 5 + k;
                        if (in.a) ir_click = true;
                    }
                }
            }

            if (online_row == 0 && bba_cnt > 0) {
                if (in.left_down)  { online_game = (online_game + bba_cnt - 1) % bba_cnt; sound_play(SFX_SLIDE); }
                if (in.right_down) { online_game = (online_game + 1) % bba_cnt; sound_play(SFX_SLIDE); }
            } else if (online_row == 1) {
                if (in.a || ir_click) {
                    edit_target = EDIT_RELAY_HOST;
                    snprintf(edit_buf, sizeof(edit_buf), "%s", prefs.relay_host);
                    edit_max = 48;
                    kb_idx = 0;
                    edit_return_scr = SCR_ONLINE;
                    sound_play(SFX_SELECT);
                    screen = SCR_TEXT_EDIT;
                    continue;
                }
            } else if (online_row == 2) {
                if (in.one) {
                    random_room_code(room_code, frame * 2654435761u);
                    sound_play(SFX_SELECT);
                } else if (in.a || ir_click) {
                    edit_target = EDIT_ROOM_CODE;
                    snprintf(edit_buf, sizeof(edit_buf), "%.4s", room_code);
                    edit_max = 4;
                    kb_idx = 0;
                    edit_return_scr = SCR_ONLINE;
                    sound_play(SFX_SELECT);
                    screen = SCR_TEXT_EDIT;
                    continue;
                }
            } else if (online_row == 3) {
                if (in.left_down)  { online_slot = (online_slot == 1) ? 4 : (online_slot - 1); sound_play(SFX_SLIDE); }
                if (in.right_down) { online_slot = (online_slot == 4) ? 1 : (online_slot + 1); sound_play(SFX_SLIDE); }
                if (in.a || ir_click) {
                    edit_target = EDIT_NICKNAME;
                    snprintf(edit_buf, sizeof(edit_buf), "%s", prefs.nickname);
                    edit_max = 12;
                    kb_idx = 0;
                    edit_return_scr = SCR_ONLINE;
                    sound_play(SFX_SELECT);
                    screen = SCR_TEXT_EDIT;
                    continue;
                }
            } else if (online_row == 4) {
                if (in.left_down)  { online_act = (online_act + 2) % 3; sound_play(SFX_SLIDE); }
                if (in.right_down) { online_act = (online_act + 1) % 3; sound_play(SFX_SLIDE); }
                if (in.a || ir_click) {
                    if (online_act == 0) {
                        if (bba_cnt <= 0) {
                            snprintf(toast_msg, sizeof(toast_msg), "No BBA game found (MKDD/Kirby/1080/PSO)");
                            toast_frames = 140;
                        } else {
                            int gidx = bba_list[online_game];
                            const GameEntry *bg = &lib->items[gidx];
                            if (bg->bba_mode == 1) {
                                if (online_slot == 1) online_req_create(&prefs, bg, room_code);
                                else online_req_join(&prefs, room_code);

                                char rerr[96] = "";
                                if (online_write_relay_cfg(prefs.relay_host, prefs.relay_port,
                                                           room_code, online_slot, bg->id,
                                                           lib->usb_mounted, rerr, sizeof(rerr))) {
                                    char badge[64];
                                    snprintf(badge, sizeof(badge), "BBA Room %.4s (10.13.37.%d)", room_code, online_slot);
                                    launch_game_now(&ncfg, &prefs, lib, gidx, NULL, true, true, badge, err_msg, sizeof(err_msg));
                                } else {
                                    snprintf(toast_msg, sizeof(toast_msg), "%s", rerr);
                                    toast_frames = 160;
                                }
                            } else {
                                launch_game_now(&ncfg, &prefs, lib, gidx, NULL, true, false,
                                                "BBA Direct Online (PSO/Homeland)", err_msg, sizeof(err_msg));
                            }
                        }
                    } else if (online_act == 1) {
                        online_req_refresh(&prefs);
                        sound_play(SFX_SELECT);
                    } else if (online_act == 2) {
                        if (bba_cnt > 0) {
                            int gidx = bba_list[online_game];
                            launch_game_now(&ncfg, &prefs, lib, gidx, NULL, true, false,
                                            "Local BBA LAN / XLink Mode", err_msg, sizeof(err_msg));
                        } else {
                            snprintf(toast_msg, sizeof(toast_msg), "No BBA title found on SD/USB");
                            toast_frames = 120;
                        }
                    }
                }
            } else if (online_row >= 5 && (in.a || ir_click)) {
                int ridx = online_row - 5;
                if (ridx < ost.room_count) {
                    const OnlineRoom *rm = &ost.rooms[ridx];
                    snprintf(room_code, sizeof(room_code), "%.4s", rm->code);
                    online_slot = (rm->players >= 1 && rm->players < 8) ? (rm->players + 1) : 2;
                    int match_idx = -1;
                    for (int k = 0; k < bba_cnt; k++) {
                        if (strncmp(lib->items[bba_list[k]].id, rm->game_id, 3) == 0) {
                            online_game = k;
                            match_idx = bba_list[k];
                            break;
                        }
                    }
                    if (match_idx >= 0) {
                        online_req_join(&prefs, room_code);
                        char rerr[96] = "";
                        if (online_write_relay_cfg(prefs.relay_host, prefs.relay_port,
                                                   room_code, online_slot, lib->items[match_idx].id,
                                                   lib->usb_mounted, rerr, sizeof(rerr))) {
                            char badge[64];
                            snprintf(badge, sizeof(badge), "Joining %.4s (10.13.37.%d)", room_code, online_slot);
                            launch_game_now(&ncfg, &prefs, lib, match_idx, NULL, true, true, badge, err_msg, sizeof(err_msg));
                        } else {
                            snprintf(toast_msg, sizeof(toast_msg), "%s", rerr);
                            toast_frames = 150;
                        }
                    } else {
                        snprintf(toast_msg, sizeof(toast_msg), "Game %.6s not found on your SD/USB", rm->game_id);
                        toast_frames = 140;
                    }
                }
            }

            gfx_begin_frame();
            gfx_ipl_backdrop(frame);
            if (vmode == VIEW_IPL_RING) draw_ipl_orbit_ring(lib, cur_scroll, frame, cube_ry, cube_rx);
            else draw_ipl_coverflow(lib, cur_scroll, frame, cube_ry, cube_rx);
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(4, 3, 14, 165));

            gfx_ipl_panel(px, py, pw, ph, 14.0f);
            gfx_wii_rounded_rect(px + 2, py + 2, pw - 4, 34, 12.0f, IPL_INDIGO_HI, IPL_INDIGO_LO);
            gfx_text_shadow(px + 16, py + 13, 1.15f, IPL_WHITE, "NINTENDOESN'T ONLINE  (BBA HUB)");
            char ip_pill[40];
            snprintf(ip_pill, sizeof(ip_pill), "%s", ost.wifi_ready ? ost.local_ip : "WII WI-FI");
            gfx_text_shadow(px + pw - gfx_text_width(0.95f, ip_pill) - 16, py + 14, 0.95f, IPL_CYAN, ip_pill);

            gfx_wii_rounded_rect(px + 16, py + 39, pw - 32, 16, 6.0f, RGBA(18, 16, 52, 235), RGBA(12, 10, 38, 235));
            gfx_text_clipped(px + 24, py + 43, pw - 48, 0.88f, IPL_CYAN, ost.status_msg);

            gfx_ipl_button(px + 16, ry0, pw - 32, 28, 8.0f, online_row == 0, online_row == 0, false);
            gfx_text_shadow(px + 26, ry0 + 10, 0.95f, IPL_MUTED, "BBA GAME [L/R]:");
            if (bba_cnt > 0) {
                const GameEntry *bg = &lib->items[bba_list[online_game]];
                char gdisp[48];
                snprintf(gdisp, sizeof(gdisp), "%.28s [%s]", bg->name, (bg->bba_mode == 1) ? "LAN" : "NET");
                gfx_text_clipped(px + 162, ry0 + 10, pw - 190, 0.98f, IPL_CYAN, gdisp);
            } else {
                gfx_text_shadow(px + 162, ry0 + 10, 0.95f, IPL_AMBER, "No BBA titles on SD/USB");
            }

            f32 r1y = ry0 + 32.0f;
            gfx_ipl_button(px + 16, r1y, pw - 32, 28, 8.0f, online_row == 1, online_row == 1, false);
            gfx_text_shadow(px + 26, r1y + 10, 0.95f, IPL_MUTED, "LOBBY SERVER [A]:");
            char sdisp[64];
            snprintf(sdisp, sizeof(sdisp), "%.34s:%u", prefs.relay_host, (unsigned)prefs.relay_port);
            gfx_text_clipped(px + 178, r1y + 10, pw - 204, 0.95f, IPL_WHITE, sdisp);

            f32 r2y = ry0 + 64.0f;
            gfx_ipl_button(px + 16, r2y, pw - 32, 28, 8.0f, online_row == 2, online_row == 2, false);
            gfx_text_shadow(px + 26, r2y + 10, 0.95f, IPL_MUTED, "ROOM CODE [A/1]:");
            char cdisp[48];
            snprintf(cdisp, sizeof(cdisp), "%.4s   (Press [1] for Random)", room_code);
            gfx_text_shadow(px + 178, r2y + 10, 1.0f, IPL_LAVENDER, cdisp);

            f32 r3y = ry0 + 96.0f;
            gfx_ipl_button(px + 16, r3y, pw - 32, 28, 8.0f, online_row == 3, online_row == 3, false);
            gfx_text_shadow(px + 26, r3y + 10, 0.95f, IPL_MUTED, "ROLE [L/R] / NICK [A]:");
            char ndisp[56];
            snprintf(ndisp, sizeof(ndisp), "%s (10.13.37.%d) | %s",
                     (online_slot == 1) ? "HOST" : "GUEST", online_slot, prefs.nickname);
            gfx_text_clipped(px + 206, r3y + 10, pw - 232, 0.94f, IPL_GREEN, ndisp);

            f32 ay = ry0 + 132.0f;
            f32 aw = (pw - 32.0f - 16.0f) / 3.0f;
            const char *albls[3] = { "LAUNCH BBA ROOM", "REFRESH LOBBY", "LOCAL LAN / PSO" };
            for (int a = 0; a < 3; a++) {
                f32 ax = px + 16.0f + (f32)a * (aw + 8.0f);
                bool sel = (online_row == 4 && online_act == a);
                gfx_ipl_button(ax, ay, aw, 30, 10.0f, sel, sel, (a == 0));
                gfx_text_center(ax + aw * 0.5f, ay + 11, 0.92f, sel || a == 0 ? IPL_WHITE : IPL_SILVER, albls[a]);
            }

            f32 lhdr_y = ay + 38.0f;
            gfx_text_shadow(px + 18, lhdr_y, 0.95f, IPL_LAVENDER, "LIVE LOBBY ROOMS (Click or Press [A] to Join):");

            f32 lry0 = lhdr_y + 16.0f;
            if (ost.room_count == 0) {
                gfx_wii_rounded_rect(px + 16, lry0, pw - 32, 92, 8.0f, RGBA(18, 14, 48, 225), RGBA(10, 8, 30, 235));
                gfx_wii_rounded_outline(px + 16, lry0, pw - 32, 92, 8.0f, 1.2f, RGBA(102, 88, 192, 185));
                gfx_text_center(320, lry0 + 20, 0.95f, IPL_MUTED, "No public rooms listed yet.");
                gfx_text_center(320, lry0 + 42, 0.90f, IPL_SILVER, "Launch any BBA title directly with LOCAL LAN / PSO or Room Code.");
                gfx_text_center(320, lry0 + 62, 0.88f, IPL_CYAN, "1080 Avalanche & PSO US-QWERTY helper cheats available in [1] Game!");
            } else {
                int shown = (ost.room_count > 4) ? 4 : ost.room_count;
                for (int k = 0; k < shown; k++) {
                    const OnlineRoom *rm = &ost.rooms[k];
                    f32 lry = lry0 + (f32)k * 29.0f;
                    bool sel = (online_row == 5 + k);
                    gfx_ipl_button(px + 16, lry, pw - 32, 26, 8.0f, sel, sel, false);
                    char rline[96];
                    snprintf(rline, sizeof(rline), "[%.4s]  %.24s  | Host: %.12s  (%d/%d)",
                             rm->code, rm->game_name, rm->host_nick, rm->players, rm->max_players);
                    gfx_text_clipped(px + 26, lry + 9, pw - 52, 0.92f, sel ? IPL_WHITE : IPL_SILVER, rline);
                }
            }

            if (toast_frames > 0) {
                gfx_text_center(320, py + ph - 32, 0.92f, IPL_AMBER, toast_msg);
            }
            gfx_text_center(320, py + ph - 16, 0.88f, IPL_MUTED,
                            "MKDD/Kirby/1080: LAN Mode in-game  |  PSO: DHCP Auto + DNS  |  [B] Back");
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 7. BUILT-IN GECKO CHEAT MANAGER (.TXT DOWNLOADER + .GCT BUILD) */
        /* ============================================================== */
        if (screen == SCR_CHEATS && cheat_list) {
            GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
            CheatDlStatus cdl;
            cheats_get_dl_status(&cdl);

            /* Auto-reload list the moment Wi-Fi download finishes! */
            if (cdl.running) {
                cheat_dl_was_run = true;
            } else if (cheat_dl_was_run) {
                cheat_dl_was_run = false;
                if (cdl.done_ok) {
                    cheats_load(g, cheat_list);
                    cheat_sel = 0;
                    cheat_scroll = 0;
                    cheat_on_btns = (cheat_list->count == 0);
                    sound_play(SFX_SELECT);
                }
                snprintf(toast_msg, sizeof(toast_msg), "%.90s", cdl.status_msg);
                toast_frames = 150;
            }

            if (cheat_list->count == 0) cheat_on_btns = true;

            const int VIS_ROWS = 11;
            if (cheat_on_btns) {
                if (in.left_down)  { cheat_btn_idx = (cheat_btn_idx + 2) % 3; sound_play(SFX_SLIDE); }
                if (in.right_down) { cheat_btn_idx = (cheat_btn_idx + 1) % 3; sound_play(SFX_SLIDE); }
                if (in.up_down && cheat_list->count > 0) {
                    cheat_on_btns = false;
                    sound_play(SFX_SLIDE);
                }
            } else if (cheat_list->count > 0) {
                if (in.up_down) {
                    if (cheat_sel > 0) cheat_sel--;
                    else { cheat_on_btns = true; cheat_btn_idx = 1; }
                    sound_play(SFX_SLIDE);
                }
                if (in.down_down) {
                    if (cheat_sel < cheat_list->count - 1) cheat_sel++;
                    else { cheat_on_btns = true; cheat_btn_idx = 1; }
                    sound_play(SFX_SLIDE);
                }
                if (in.left_down)  { cheat_sel -= VIS_ROWS; if (cheat_sel < 0) cheat_sel = 0; sound_play(SFX_SLIDE); }
                if (in.right_down) { cheat_sel += VIS_ROWS; if (cheat_sel >= cheat_list->count) cheat_sel = cheat_list->count - 1; sound_play(SFX_SLIDE); }
                if (cheat_sel < cheat_scroll) cheat_scroll = cheat_sel;
                if (cheat_sel >= cheat_scroll + VIS_ROWS) cheat_scroll = cheat_sel - VIS_ROWS + 1;
            }

            f32 px = 46, py = 20, pw = 548, ph = 440;
            f32 ry0 = py + 58;
            f32 btn_y = py + ph - 52;
            f32 btn_w = (pw - 32.0f - 16.0f) / 3.0f;

            bool ir_toggle = false;
            int  act_btn   = -1;
            if (in.ir_valid) {
                for (int r = 0; r < VIS_ROWS; r++) {
                    int idx = cheat_scroll + r;
                    if (idx >= cheat_list->count) break;
                    if (pt_in(in.ir_x, in.ir_y, px + 16, ry0 + (f32)r * 28.0f, pw - 32, 26)) {
                        cheat_on_btns = false;
                        cheat_sel = idx;
                        if (in.a) ir_toggle = true;
                    }
                }
                for (int b = 0; b < 3; b++) {
                    if (pt_in(in.ir_x, in.ir_y, px + 16 + (f32)b * (btn_w + 8.0f), btn_y, btn_w, 28)) {
                        cheat_on_btns = true;
                        cheat_btn_idx = b;
                        if (in.a) act_btn = b;
                    }
                }
            }

            if (in.a && cheat_on_btns && act_btn < 0) {
                act_btn = cheat_btn_idx;
            } else if ((in.a && !cheat_on_btns && act_btn < 0) || ir_toggle) {
                if (cheat_list->count > 0 && cheat_sel < cheat_list->count) {
                    cheat_list->items[cheat_sel].enabled = !cheat_list->items[cheat_sel].enabled;
                    sound_play(SFX_SELECT);
                }
            }

            if (in.one || act_btn == 0) {
                /* Download .txt cheats over Wi-Fi */
                if (!cdl.running) {
                    cheats_start_download(g);
                    sound_play(SFX_SELECT);
                }
            } else if (in.plus || act_btn == 1) {
                /* Compile enabled cheats -> /codes/<ID6>.gct */
                if (cheats_compile_gct(g, cheat_list, toast_msg, sizeof(toast_msg))) {
                    int en = 0;
                    for (int i = 0; i < cheat_list->count; i++) if (cheat_list->items[i].enabled) en++;
                    g->has_cheat = (en > 0);
                    if (en > 0) edit_prof.cheats = OVR_ON;
                    sound_play(SFX_FAV);
                }
                toast_frames = 150;
            } else if (in.two || act_btn == 2) {
                /* Clear all checkboxes */
                for (int i = 0; i < cheat_list->count; i++) cheat_list->items[i].enabled = false;
                sound_play(SFX_BACK);
                snprintf(toast_msg, sizeof(toast_msg), "Unchecked all cheats (press [+] Save GCT to apply)");
                toast_frames = 100;
            } else if (in.b) {
                sound_play(SFX_BACK);
                screen = SCR_GAME_OPTS;
                continue;
            }

            int enabled_cnt = 0;
            for (int i = 0; i < cheat_list->count; i++) if (cheat_list->items[i].enabled) enabled_cnt++;

            gfx_begin_frame();
            gfx_ipl_backdrop(frame);
            if (vmode == VIEW_IPL_RING) draw_ipl_orbit_ring(lib, cur_scroll, frame, cube_ry, cube_rx);
            else draw_ipl_coverflow(lib, cur_scroll, frame, cube_ry, cube_rx);
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(4, 3, 14, 165));

            gfx_ipl_panel(px, py, pw, ph, 14.0f);
            gfx_wii_rounded_rect(px + 2, py + 2, pw - 4, 34, 12.0f, IPL_INDIGO_HI, IPL_INDIGO_LO);

            char chdr[84];
            snprintf(chdr, sizeof(chdr), "GECKO CHEATS [%.6s]  (%d / %d ON)",
                     g->id, enabled_cnt, cheat_list->count);
            gfx_text_shadow(px + 16, py + 13, 1.12f, IPL_WHITE, chdr);

            /* Status / Download progress strip */
            gfx_wii_rounded_rect(px + 16, py + 39, pw - 32, 16, 6.0f, RGBA(18, 16, 52, 235), RGBA(12, 10, 38, 235));
            const char *sline = cdl.running ? cdl.status_msg
                              : (toast_frames > 0 ? toast_msg : (cheat_list->has_txt ? "Loaded /txtcodes/ - Check codes & press [+] Save GCT" : "No .txt cheat list yet - Press [1] Download via Wi-Fi!"));
            gfx_text_clipped(px + 24, py + 43, pw - 48, 0.88f, cdl.running ? IPL_AMBER : IPL_CYAN, sline);

            if (cheat_list->count == 0) {
                gfx_wii_rounded_rect(px + 24, ry0 + 36, pw - 48, 130, 10.0f, RGBA(18, 14, 48, 225), RGBA(10, 8, 30, 235));
                gfx_wii_rounded_outline(px + 24, ry0 + 36, pw - 48, 130, 10.0f, 1.2f, RGBA(110, 96, 200, 195));
                gfx_text_center(320, ry0 + 62, 1.15f, IPL_LAVENDER, "NO CHEAT LIST FOUND ON SD/USB");
                gfx_text_center(320, ry0 + 92, 0.94f, IPL_SILVER, "Press [1] (or click DOWNLOAD WI-FI) to fetch");
                gfx_text_center(320, ry0 + 112, 0.94f, IPL_CYAN, "Gecko codes from codes.rc24.xyz automatically!");
                gfx_text_center(320, ry0 + 136, 0.86f, IPL_MUTED, "Or place your own file at sd:/txtcodes/<GAMEID>.txt");
            } else {
                for (int r = 0; r < VIS_ROWS; r++) {
                    int idx = cheat_scroll + r;
                    if (idx >= cheat_list->count) break;
                    const CheatItem *it = &cheat_list->items[idx];
                    f32 ry = ry0 + (f32)r * 28.0f;
                    bool sel = (!cheat_on_btns && idx == cheat_sel);
                    gfx_ipl_button(px + 16, ry, pw - 32, 26, 7.0f, sel, sel, false);

                    gfx_text_shadow(px + 24, ry + 9, 0.95f,
                                    it->enabled ? IPL_GREEN : IPL_MUTED,
                                    it->enabled ? "[X]" : "[ ]");
                    gfx_text_clipped(px + 58, ry + 9, pw - 134, 0.94f,
                                     sel ? IPL_WHITE : (it->enabled ? IPL_GREEN : IPL_SILVER), it->name);

                    char lcnt[16];
                    snprintf(lcnt, sizeof(lcnt), "%dL", it->word_cnt / 2);
                    f32 lw = gfx_text_width(0.88f, lcnt);
                    gfx_text_shadow(px + pw - lw - 24, ry + 9, 0.88f, IPL_MUTED, lcnt);
                }
            }

            /* Bottom 3 Action Pills (fully navigable with D-Pad / GC Stick / IR!) */
            const char *cbl[3] = { "[1] DOWNLOAD WI-FI", "[+] SAVE & BUILD GCT", "[2] CLEAR ALL" };
            for (int b = 0; b < 3; b++) {
                f32 bx = px + 16.0f + (f32)b * (btn_w + 8.0f);
                bool sel = (cheat_on_btns && cheat_btn_idx == b);
                bool hov = in.ir_valid && pt_in(in.ir_x, in.ir_y, bx, btn_y, btn_w, 28);
                gfx_ipl_button(bx, btn_y, btn_w, 28, 9.0f, sel || hov, sel || hov, sel || (b == 1 && !cheat_on_btns));
                gfx_text_center(bx + btn_w * 0.5f, btn_y + 10, 0.90f, (sel || hov || b == 1) ? IPL_WHITE : IPL_SILVER, cbl[b]);
            }

            gfx_text_center(320, py + ph - 16, 0.88f, IPL_MUTED,
                            "[U/D] Scroll  [L/R] Page  [A] Toggle  [+] Save GCT  [1] Wi-Fi  [B] Back");
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 7B. ON-DEVICE USB CONTROLLER MAPPER & LIVE PACKET MONITOR      */
        /* ============================================================== */
        if (screen == SCR_USBMAP) {
            static const char *STEP_NAMES[18] = {
                "PRESS  [A]  BUTTON",
                "PRESS  [B]  BUTTON",
                "PRESS  [X]  BUTTON",
                "PRESS  [Y]  BUTTON",
                "PRESS  [Z]  (RB / R1)",
                "PRESS  [L]  TRIGGER CLICK",
                "PRESS  [R]  TRIGGER CLICK",
                "PRESS  [START]  (+ / OPTIONS)",
                "PRESS  D-PAD  UP",
                "PRESS  D-PAD  DOWN",
                "PRESS  D-PAD  LEFT",
                "PRESS  D-PAD  RIGHT",
                "PUSH   LEFT STICK  RIGHT",
                "PUSH   LEFT STICK  DOWN",
                "PUSH   C-STICK     RIGHT",
                "PUSH   C-STICK     DOWN",
                "HOLD   L ANALOG TRIGGER (OPT)",
                "HOLD   R ANALOG TRIGGER (OPT)"
            };

            UsbRawInfo ur;
            usbpad_get_raw(&ur);

            u32 wd_raw = WPAD_ButtonsDown(0);
            u16 gd_raw = PAD_ButtonsDown(0);
            bool host_b   = (wd_raw & (WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B)) || (gd_raw & PAD_BUTTON_B);
            bool host_skp = (wd_raw & (WPAD_BUTTON_1 | WPAD_CLASSIC_BUTTON_X)) || (gd_raw & PAD_BUTTON_X);

            f32 px = 44, py = 20, pw = 552, ph = 440;
            f32 btn_y = py + ph - 58;
            f32 btn_w = (pw - 48.0f) / 3.0f;

            if (umap_mode == 0) {
                if (in.left_down)  { umap_btn_idx = (umap_btn_idx + 2) % 3; sound_play(SFX_SLIDE); }
                if (in.right_down) { umap_btn_idx = (umap_btn_idx + 1) % 3; sound_play(SFX_SLIDE); }

                int act = -1;
                if (in.a) act = umap_btn_idx;
                if (in.ir_valid) {
                    for (int b = 0; b < 3; b++) {
                        f32 bx = px + 16.0f + (f32)b * (btn_w + 8.0f);
                        if (pt_in(in.ir_x, in.ir_y, bx, btn_y, btn_w, 28)) {
                            umap_btn_idx = b;
                            if (in.a) act = b;
                        }
                    }
                }
                if (in.b) {
                    sound_play(SFX_BACK);
                    screen = SCR_SETTINGS;
                    continue;
                }

                if (act == 0) {
                    if (!ur.connected) {
                        snprintf(toast_msg, sizeof(toast_msg), "Plug in a USB controller first!");
                        toast_frames = 120;
                    } else if (ur.is_ven) {
                        snprintf(toast_msg, sizeof(toast_msg), "Xbox One uses built-in native GIP driver!");
                        toast_frames = 140;
                    } else {
                        memset(&umap_cfg, 0, sizeof(umap_cfg));
                        umap_cfg.vid = ur.vid;
                        umap_cfg.pid = ur.pid;
                        snprintf(umap_cfg.name, sizeof(umap_cfg.name), "%s", ur.name);
                        memcpy(umap_base, ur.raw, 64);
                        memcpy(umap_min,  ur.raw, 64);
                        memcpy(umap_max,  ur.raw, 64);
                        umap_calib_fr = 0;
                        umap_step     = 0;
                        umap_wait_rel = false;
                        umap_mode     = 1;
                        sound_play(SFX_SELECT);
                    }
                } else if (act == 1) {
                    if (!umap_has_map || umap_cfg.vid == 0) {
                        snprintf(toast_msg, sizeof(toast_msg), "Run START REMAP first!");
                        toast_frames = 120;
                    } else {
                        char saved_p[96] = "";
                        if (usbpad_save_ini(&umap_cfg, lib->sd_mounted, lib->usb_mounted, saved_p, sizeof(saved_p))) {
                            snprintf(toast_msg, sizeof(toast_msg), "Saved %s", saved_p);
                            sound_play(SFX_SELECT);
                        } else {
                            snprintf(toast_msg, sizeof(toast_msg), "Failed to write /controllers/*.ini");
                        }
                        toast_frames = 160;
                    }
                } else if (act == 2) {
                    if (ur.connected && usbpad_delete_ini(ur.vid, ur.pid, lib->sd_mounted, lib->usb_mounted)) {
                        snprintf(toast_msg, sizeof(toast_msg), "Deleted custom .ini (using built-in)");
                        sound_play(SFX_BACK);
                    } else {
                        snprintf(toast_msg, sizeof(toast_msg), "No custom .ini found for this device");
                    }
                    toast_frames = 140;
                }
            } else if (umap_mode == 1) {
                if (!ur.connected || host_b) {
                    umap_mode = 0;
                    sound_play(SFX_BACK);
                } else {
                    int n = (ur.pkt_len > 32) ? 32 : ur.pkt_len;
                    for (int i = 0; i < n; i++) {
                        if (ur.raw[i] < umap_min[i]) umap_min[i] = ur.raw[i];
                        if (ur.raw[i] > umap_max[i]) umap_max[i] = ur.raw[i];
                    }
                    umap_calib_fr++;
                    if (umap_calib_fr >= 32) {
                        memcpy(umap_base, ur.raw, 64);
                        umap_mode = 2;
                        umap_step = 0;
                        umap_wait_rel = false;
                        sound_play(SFX_SELECT);
                    }
                }
            } else if (umap_mode == 2) {
                if (!ur.connected || host_b) {
                    umap_mode = 0;
                    sound_play(SFX_BACK);
                } else if (host_skp) {
                    umap_step++;
                    umap_wait_rel = false;
                    sound_play(SFX_SLIDE);
                } else {
                    int n = (ur.pkt_len > 24) ? 24 : ur.pkt_len;
                    int start_b = (n >= 12 && umap_base[0] != 0) ? 1 : 0;

                    if (umap_wait_rel) {
                        int d = (int)ur.raw[umap_last_off] - (int)umap_base[umap_last_off];
                        if (d < 0) d = -d;
                        if (d <= 6) {
                            umap_wait_rel = false;
                            umap_step++;
                        }
                    } else if (umap_step < 12) {
                        int best_off = -1;
                        u8  best_val = 0;
                        bool best_hat = false;
                        u8   best_sh  = 0;

                        for (int i = start_b; i < n; i++) {
                            int jitter = (int)umap_max[i] - (int)umap_min[i];
                            if (jitter > 4) continue;
                            if (ur.raw[i] == umap_base[i]) continue;
                            u8 diff = (u8)(ur.raw[i] ^ umap_base[i]);
                            int diff_mag = (int)ur.raw[i] - (int)umap_base[i];
                            if (diff_mag < 0) diff_mag = -diff_mag;

                            if (umap_step >= 8 && umap_step <= 11) {
                                u8 lo_b = umap_base[i] & 0x0F, lo_c = ur.raw[i] & 0x0F;
                                u8 hi_b = (umap_base[i] >> 4) & 0x0F, hi_c = (ur.raw[i] >> 4) & 0x0F;
                                if (lo_b != lo_c && lo_b >= 8 && lo_c <= 7) {
                                    best_off = i; best_val = lo_c; best_hat = true; best_sh = 0; break;
                                }
                                if (hi_b != hi_c && hi_b >= 8 && hi_c <= 7) {
                                    best_off = i; best_val = (u8)(hi_c << 4); best_hat = true; best_sh = 4; break;
                                }
                            }

                            u8 added = (u8)(ur.raw[i] & ~umap_base[i]);
                            if (added != 0 && (added & (added - 1)) == 0) {
                                best_off = i; best_val = added; best_hat = false; break;
                            }
                            if (diff != 0 && (diff & (diff - 1)) == 0 && diff_mag <= 128) {
                                best_off = i; best_val = diff; best_hat = false; break;
                            }
                        }

                        if (best_off >= 0) {
                            UsbBtnMap bm = { true, (u8)best_off, best_val };
                            switch (umap_step) {
                                case 0:  umap_cfg.a = bm; break;
                                case 1:  umap_cfg.b = bm; break;
                                case 2:  umap_cfg.x = bm; break;
                                case 3:  umap_cfg.y = bm; break;
                                case 4:  umap_cfg.z = bm; break;
                                case 5:  umap_cfg.l = bm; break;
                                case 6:  umap_cfg.r = bm; break;
                                case 7:  umap_cfg.s = bm; break;
                                case 8:  umap_cfg.up    = bm; if (best_hat) { umap_cfg.dpad_hat = true; umap_cfg.dpad_shift = best_sh; } break;
                                case 9:  umap_cfg.down  = bm; if (best_hat) { umap_cfg.dpad_hat = true; umap_cfg.dpad_shift = best_sh; } break;
                                case 10: umap_cfg.left  = bm; if (best_hat) { umap_cfg.dpad_hat = true; umap_cfg.dpad_shift = best_sh; } break;
                                case 11: umap_cfg.right = bm; if (best_hat) { umap_cfg.dpad_hat = true; umap_cfg.dpad_shift = best_sh; } break;
                            }
                            umap_last_off = (u8)best_off;
                            umap_wait_rel = true;
                            sound_play(SFX_SELECT);
                        }
                    } else {
                        int best_off = -1, best_mag = 47;
                        for (int i = start_b; i < n; i++) {
                            int d = (int)ur.raw[i] - (int)umap_base[i];
                            if (d < 0) d = -d;
                            if (d > best_mag) { best_mag = d; best_off = i; }
                        }
                        if (best_off >= 0) {
                            switch (umap_step) {
                                case 12: umap_cfg.has_stick_x  = true; umap_cfg.stick_x  = (u8)best_off; break;
                                case 13: umap_cfg.has_stick_y  = true; umap_cfg.stick_y  = (u8)best_off; break;
                                case 14: umap_cfg.has_cstick_x = true; umap_cfg.cstick_x = (u8)best_off; break;
                                case 15: umap_cfg.has_cstick_y = true; umap_cfg.cstick_y = (u8)best_off; break;
                                case 16: umap_cfg.has_l_analog = true; umap_cfg.l_analog = (u8)best_off; break;
                                case 17: umap_cfg.has_r_analog = true; umap_cfg.r_analog = (u8)best_off; break;
                            }
                            umap_last_off = (u8)best_off;
                            umap_wait_rel = true;
                            sound_play(SFX_SELECT);
                        }
                    }
                }

                if (umap_step >= 18) {
                    umap_mode = 0;
                    umap_has_map = true;
                    umap_btn_idx = 1;
                    char saved_p[96] = "";
                    if (usbpad_save_ini(&umap_cfg, lib->sd_mounted, lib->usb_mounted, saved_p, sizeof(saved_p))) {
                        snprintf(toast_msg, sizeof(toast_msg), "Mapped & saved %s!", saved_p);
                    } else {
                        snprintf(toast_msg, sizeof(toast_msg), "Mapping ready! Press SAVE .INI");
                    }
                    toast_frames = 180;
                    sound_play(SFX_SELECT);
                }
            }

            gfx_begin_frame();
            gfx_ipl_backdrop(frame);
            if (vmode == VIEW_IPL_RING) draw_ipl_orbit_ring(lib, cur_scroll, frame, cube_ry, cube_rx);
            else draw_ipl_coverflow(lib, cur_scroll, frame, cube_ry, cube_rx);
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(4, 3, 14, 170));

            gfx_ipl_panel(px, py, pw, ph, 14.0f);
            gfx_wii_rounded_rect(px + 2, py + 2, pw - 4, 34, 12.0f, IPL_INDIGO_HI, IPL_INDIGO_LO);
            gfx_text_shadow(px + 16, py + 13, 1.15f, IPL_WHITE, "USB CONTROLLER MAPPER");
            char st_r[32];
            snprintf(st_r, sizeof(st_r), ur.connected ? "VID:%04X PID:%04X" : "NO USB PAD", ur.vid, ur.pid);
            gfx_text_shadow(px + pw - gfx_text_width(0.95f, st_r) - 16, py + 14, 0.95f,
                            ur.connected ? IPL_CYAN : IPL_MUTED, st_r);

            gfx_wii_rounded_rect(px + 16, py + 42, pw - 32, 42, 8.0f, RGBA(18, 16, 52, 235), RGBA(12, 10, 38, 235));
            if (ur.connected) {
                bool has_ini = usbpad_has_ini(ur.vid, ur.pid, false) || usbpad_has_ini(ur.vid, ur.pid, true);
                char dline1[96], dline2[96];
                snprintf(dline1, sizeof(dline1), "DEVICE: %s   |   PACKETS: %u   |   LEN: %uB",
                         ur.name, (unsigned)ur.pkt_count, (unsigned)ur.pkt_len);
                snprintf(dline2, sizeof(dline2), "CONFIG: %s   (/controllers/%04X_%04X.ini)",
                         has_ini ? "CUSTOM .INI ACTIVE" : "BUILT-IN / DEFAULT", ur.vid, ur.pid);
                gfx_text_shadow(px + 26, py + 50, 0.90f, IPL_WHITE, dline1);
                gfx_text_shadow(px + 26, py + 66, 0.86f, has_ini ? IPL_GREEN : IPL_SILVER, dline2);
            } else {
                gfx_text_center(320, py + 58, 0.96f, IPL_MUTED, "Plug any USB controller into a Wii USB port...");
            }

            gfx_wii_rounded_rect(px + 16, py + 92, pw - 32, 64, 8.0f, RGBA(14, 12, 40, 240), RGBA(9, 8, 28, 240));
            gfx_text_shadow(px + 26, py + 100, 0.86f, IPL_LAVENDER, "LIVE RAW USB REPORT (BYTES 00-15):");
            if (ur.connected && ur.pkt_count > 0) {
                for (int i = 0; i < 16; i++) {
                    f32 hx = px + 26.0f + (f32)(i % 8) * 62.0f;
                    f32 hy = py + 118.0f + (f32)(i / 8) * 18.0f;
                    char hb[12];
                    snprintf(hb, sizeof(hb), "%02X:%02X", i, ur.raw[i]);
                    bool chg = (umap_mode > 0 && ur.raw[i] != umap_base[i]);
                    gfx_text_shadow(hx, hy, 0.88f, chg ? IPL_CYAN : IPL_SILVER, hb);
                }
            } else {
                gfx_text_center(320, py + 128, 0.88f, IPL_MUTED, "(waiting for USB input packets...)");
            }

            f32 wy = py + 166;
            gfx_wii_rounded_rect(px + 16, wy, pw - 32, 198, 10.0f, RGBA(22, 18, 62, 235), RGBA(12, 10, 38, 235));
            if (umap_mode == 1) {
                gfx_text_center(320, wy + 72, 1.25f, IPL_CYAN, "CALIBRATING IDLE BASELINE...");
                gfx_text_center(320, wy + 104, 0.96f, IPL_SILVER, "Keep hands OFF all buttons & sticks!");
            } else if (umap_mode == 2) {
                char sp[48];
                snprintf(sp, sizeof(sp), "STEP %d OF 18", umap_step + 1);
                gfx_text_center(320, wy + 34, 1.0f, IPL_LAVENDER, sp);
                gfx_text_center(320, wy + 74, 1.35f, umap_wait_rel ? IPL_GREEN : IPL_WHITE,
                                umap_wait_rel ? "CAPTURED! RELEASE INPUT..." : STEP_NAMES[umap_step]);
                gfx_text_center(320, wy + 118, 0.90f, IPL_MUTED,
                                "Press input on your USB controller");
                gfx_text_center(320, wy + 148, 0.88f, IPL_SILVER,
                                "[Wiimote 1 / GC X] Skip Step     [Wiimote B / GC B] Cancel");
            } else {
                gfx_text_center(320, wy + 24, 1.05f, IPL_WHITE, "HOW ON-DEVICE REMAPPING WORKS");
                gfx_text_shadow(px + 34, wy + 54, 0.88f, IPL_SILVER, "1. Plug in any USB HID controller (PS5, PS4, 8BitDo, Switch, etc.)");
                gfx_text_shadow(px + 34, wy + 74, 0.88f, IPL_SILVER, "2. Select START REMAP below (use Wiimote or GC pad to control wizard)");
                gfx_text_shadow(px + 34, wy + 94, 0.88f, IPL_SILVER, "3. Press each GameCube button & stick when prompted");
                gfx_text_shadow(px + 34, wy + 114, 0.88f, IPL_SILVER, "4. Saves /controllers/<VID>_<PID>.ini automatically for in-game use!");
                gfx_text_shadow(px + 34, wy + 144, 0.86f, IPL_CYAN,   "Tip: Unplug GC Port 1 to use your USB controller as Player 1.");
                gfx_text_shadow(px + 34, wy + 164, 0.86f, IPL_MUTED,  "Exit Combo: R + Z + B + D-Down always returns cleanly.");
            }

            const char *ubl[3] = { "START REMAP", "SAVE .INI", "DELETE .INI" };
            for (int b = 0; b < 3; b++) {
                f32 bx = px + 16.0f + (f32)b * (btn_w + 8.0f);
                bool sel = (umap_mode == 0 && umap_btn_idx == b);
                bool hov = (umap_mode == 0 && in.ir_valid && pt_in(in.ir_x, in.ir_y, bx, btn_y, btn_w, 28));
                gfx_ipl_button(bx, btn_y, btn_w, 28, 9.0f, sel || hov, sel || hov, sel || (b == 0 && umap_mode == 0));
                gfx_text_center(bx + btn_w * 0.5f, btn_y + 10, 0.92f, (sel || hov) ? IPL_WHITE : IPL_SILVER, ubl[b]);
            }

            if (toast_frames > 0) {
                gfx_text_center(320, py + ph - 24, 0.90f, IPL_GREEN, toast_msg);
            } else {
                gfx_text_center(320, py + ph - 20, 0.88f, IPL_MUTED,
                                "[L/R] Select Button   [A] Activate   [B] Back to Options");
            }
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 8. GAMECUBE IPL ON-SCREEN KEYBOARD MODAL                       */
        /* ============================================================== */
        if (screen == SCR_TEXT_EDIT) {
            int row = kb_idx / 10;
            int col = kb_idx % 10;
            if (in.left_down)  { col = (col + 9) % 10; kb_idx = row * 10 + col; sound_play(SFX_SLIDE); }
            if (in.right_down) { col = (col + 1) % 10; kb_idx = row * 10 + col; sound_play(SFX_SLIDE); }
            if (in.up_down)    { row = (row + 3) % 4;  kb_idx = row * 10 + col; sound_play(SFX_SLIDE); }
            if (in.down_down)  { row = (row + 1) % 4;  kb_idx = row * 10 + col; sound_play(SFX_SLIDE); }

            f32 px = 86, py = 104, pw = 468, ph = 272;
            f32 gx0 = px + 18, gy0 = py + 84;
            f32 kw = 41.0f, kh = 38.0f, kgap = 2.5f;
            bool ir_click = false;
            if (in.ir_valid) {
                for (int i = 0; i < 40; i++) {
                    f32 kx = gx0 + (f32)(i % 10) * (kw + kgap);
                    f32 ky = gy0 + (f32)(i / 10) * (kh + 4.0f);
                    if (pt_in(in.ir_x, in.ir_y, kx, ky, kw, kh)) {
                        kb_idx = i;
                        if (in.a) ir_click = true;
                    }
                }
            }

            if (in.b) {
                size_t l = strlen(edit_buf);
                if (l > 0) { edit_buf[l - 1] = '\0'; sound_play(SFX_BACK); }
                else { sound_play(SFX_BACK); screen = edit_return_scr; continue; }
            }

            if (in.a || ir_click || in.plus) {
                const char *k = in.plus ? "OK" : KB_KEYS[kb_idx];
                if (strcmp(k, "OK") == 0) {
                    if (edit_target == EDIT_RELAY_HOST && edit_buf[0]) {
                        snprintf(prefs.relay_host, sizeof(prefs.relay_host), "%s", edit_buf);
                        prefs_save(&prefs);
                    } else if (edit_target == EDIT_ROOM_CODE && edit_buf[0]) {
                        snprintf(room_code, sizeof(room_code), "%.4s", edit_buf);
                        while (strlen(room_code) < 4) strcat(room_code, "X");
                    } else if (edit_target == EDIT_NICKNAME && edit_buf[0]) {
                        snprintf(prefs.nickname, sizeof(prefs.nickname), "%.15s", edit_buf);
                        prefs_save(&prefs);
                    }
                    sound_play(SFX_SELECT);
                    screen = edit_return_scr;
                    continue;
                } else if (strcmp(k, "<") == 0) {
                    size_t l = strlen(edit_buf);
                    if (l > 0) edit_buf[l - 1] = '\0';
                    sound_play(SFX_BACK);
                } else {
                    size_t l = strlen(edit_buf);
                    if ((int)l < edit_max) {
                        edit_buf[l] = k[0];
                        edit_buf[l + 1] = '\0';
                        sound_play(SFX_SELECT);
                    }
                }
            }

            gfx_begin_frame();
            gfx_ipl_backdrop(frame);
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(4, 3, 14, 155));

            gfx_ipl_panel(px, py, pw, ph, 14.0f);
            gfx_wii_rounded_rect(px + 2, py + 2, pw - 4, 30, 12.0f, IPL_INDIGO_HI, IPL_INDIGO_LO);
            const char *kt = (edit_target == EDIT_RELAY_HOST) ? "ENTER LOBBY SERVER IP / HOST"
                           : (edit_target == EDIT_ROOM_CODE)  ? "ENTER 4-LETTER ROOM CODE"
                           : "ENTER PLAYER NICKNAME";
            gfx_text_center(320, py + 11, 1.05f, IPL_WHITE, kt);

            gfx_wii_rounded_rect(px + 18, py + 40, pw - 36, 32, 8.0f, RGBA(14, 11, 38, 255), RGBA(9, 7, 26, 255));
            gfx_wii_rounded_outline(px + 18, py + 40, pw - 36, 32, 8.0f, 1.8f, IPL_CYAN);
            char show_buf[72];
            snprintf(show_buf, sizeof(show_buf), "%s_", edit_buf);
            gfx_text_shadow(px + 28, py + 50, 1.25f, IPL_WHITE, show_buf);

            for (int i = 0; i < 40; i++) {
                f32 kx = gx0 + (f32)(i % 10) * (kw + kgap);
                f32 ky = gy0 + (f32)(i / 10) * (kh + 4.0f);
                bool sel = (i == kb_idx);
                bool is_ok = (i == 39);
                gfx_ipl_button(kx, ky, kw, kh, 6.0f, sel, sel, is_ok);
                gfx_text_center(kx + kw * 0.5f, ky + 14, 1.05f, (sel || is_ok) ? IPL_WHITE : IPL_SILVER, KB_KEYS[i]);
            }

            gfx_text_center(320, py + ph - 16, 0.9f, IPL_MUTED,
                            "[A] Type   [B] Backspace   [+] Save & Done");
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
        }
    }

    sound_shutdown();
    usbpad_shutdown();
    cheats_shutdown();
    online_shutdown();
    covers_shutdown();
    games_unmount_storage(lib);
    if (cheat_list) free(cheat_list);
    free(lib);
}
