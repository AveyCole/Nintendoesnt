#include "ui.h"
#include "gfx.h"
#include "games.h"
#include "covers.h"
#include "nincfg.h"
#include "profiles.h"
#include "online.h"
#include "sound.h"

#include <gccore.h>
#include <wiiuse/wpad.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * OG Wii System Menu Palette Constants
 * ========================================================================= */
#define WII_TEXT_DARK   RGBA(42, 54, 68, 255)
#define WII_TEXT_MUTED  RGBA(96, 114, 134, 255)
#define WII_CYAN        RGBA(0, 168, 232, 255)
#define WII_CYAN_DEEP   RGBA(0, 120, 184, 255)
#define WII_GREEN_OK    RGBA(18, 152, 92, 255)
#define WII_AMBER       RGBA(214, 132, 0, 255)
#define WII_RED_ERR     RGBA(206, 48, 56, 255)
#define WII_WHITE       RGBA(255, 255, 255, 255)

typedef enum {
    SCR_COVERFLOW = 0,
    SCR_INSPECT,
    SCR_GAME_OPTS,
    SCR_SETTINGS,
    SCR_DISC_PICK,
    SCR_ONLINE,
    SCR_TEXT_EDIT
} AppScreen;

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
    "ALL", "*FAV", "REC", "2-DC", "BBA", "SAVE"
};

static const char AZ_CHARS[28] = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ";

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

static void read_inputs(InputState *in, bool ir_enabled) {
    memset(in, 0, sizeof(*in));
    WPAD_ScanPads();
    PAD_ScanPads();

    u32 wd = WPAD_ButtonsDown(0);
    u32 wh = WPAD_ButtonsHeld(0);
    u16 gd = PAD_ButtonsDown(0);
    u16 gh = PAD_ButtonsHeld(0);
    s8  gx = PAD_StickX(0);
    s8  gy = PAD_StickY(0);

    in->left_down  = (wd & (WPAD_BUTTON_LEFT  | WPAD_CLASSIC_BUTTON_LEFT))  || (gd & PAD_BUTTON_LEFT);
    in->right_down = (wd & (WPAD_BUTTON_RIGHT | WPAD_CLASSIC_BUTTON_RIGHT)) || (gd & PAD_BUTTON_RIGHT);
    in->up_down    = (wd & (WPAD_BUTTON_UP    | WPAD_CLASSIC_BUTTON_UP))    || (gd & PAD_BUTTON_UP);
    in->down_down  = (wd & (WPAD_BUTTON_DOWN  | WPAD_CLASSIC_BUTTON_DOWN))  || (gd & PAD_BUTTON_DOWN);

    in->left_held  = (wh & (WPAD_BUTTON_LEFT  | WPAD_CLASSIC_BUTTON_LEFT))  || (gh & PAD_BUTTON_LEFT)  || (gx < -40);
    in->right_held = (wh & (WPAD_BUTTON_RIGHT | WPAD_CLASSIC_BUTTON_RIGHT)) || (gh & PAD_BUTTON_RIGHT) || (gx > 40);
    in->up_held    = (wh & (WPAD_BUTTON_UP    | WPAD_CLASSIC_BUTTON_UP))    || (gh & PAD_BUTTON_UP)    || (gy > 40);
    in->down_held  = (wh & (WPAD_BUTTON_DOWN  | WPAD_CLASSIC_BUTTON_DOWN))  || (gh & PAD_BUTTON_DOWN)  || (gy < -40);

    in->a      = (wd & (WPAD_BUTTON_A     | WPAD_CLASSIC_BUTTON_A))     || (gd & PAD_BUTTON_A);
    in->a_held = (wh & (WPAD_BUTTON_A     | WPAD_CLASSIC_BUTTON_A))     || (gh & PAD_BUTTON_A);
    in->b      = (wd & (WPAD_BUTTON_B     | WPAD_CLASSIC_BUTTON_B))     || (gd & PAD_BUTTON_B);
    in->plus   = (wd & (WPAD_BUTTON_PLUS  | WPAD_CLASSIC_BUTTON_PLUS))  || (gd & PAD_TRIGGER_R);
    in->minus  = (wd & (WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_MINUS)) || (gd & PAD_TRIGGER_L);
    in->one    = (wd & (WPAD_BUTTON_1     | WPAD_CLASSIC_BUTTON_X))     || (gd & PAD_BUTTON_X);
    in->two    = (wd & (WPAD_BUTTON_2     | WPAD_CLASSIC_BUTTON_Y))     || (gd & PAD_BUTTON_Y);
    in->home   = (wd & (WPAD_BUTTON_HOME  | WPAD_CLASSIC_BUTTON_HOME))  || (gd & PAD_BUTTON_START);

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

static void draw_coverflow_3d(const GameLibrary *lib, f32 cur_scroll, u32 frame) {
    if (s_view_cnt <= 0) return;

    int center = (int)(cur_scroll + 0.5f);
    if (center < 0) center = 0;
    if (center >= s_view_cnt) center = s_view_cnt - 1;

    /* Subtle Wii Cyan spotlight glow under active 3D box on the silver gallery floor */
    f32 pulse = 0.78f + 0.22f * sinf((f32)frame * 0.06f);
    gfx_wii_rounded_rect(236, 300, 168, 12, 6,
                         RGBA(0, 182, 240, (u8)(58 * pulse)),
                         RGBA(0, 168, 232, 0));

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
                z     = -4.45f - t * 1.35f;
                rot_y = -d * 52.0f;
                scale = 1.02f - t * 0.12f;
            } else {
                f32 sign = (d > 0.0f) ? 1.0f : -1.0f;
                x     = sign * (1.56f + (ad - 1.0f) * 0.66f);
                z     = -5.80f - (ad - 1.0f) * 0.24f;
                rot_y = -sign * 56.0f;
                scale = 0.90f - (ad - 1.0f) * 0.03f;
            }

            f32 y = 0.14f;
            if (ad < 0.35f) {
                y += sinf((f32)frame * 0.045f) * 0.025f * (1.0f - ad / 0.35f);
            }

            int bright = 255 - (int)(ad * 24.0f);
            if (bright < 135) bright = 135;
            if (bright > 255) bright = 255;

            const GameEntry *g = &lib->items[s_view_idx[vi]];
            GXTexObj *tex = covers_get_tex(g, frame);
            GXColor spine = (g->bba_mode > 0)
                ? RGBA(0, 152, 218, 255)
                : ((g->fmt == FMT_DISC) ? RGBA(96, 134, 188, 255) : RGBA(112, 128, 150, 255));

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

    /* Crisp 2-frame OG Wii glossy launch banner */
    for (int f = 0; f < 2; f++) {
        gfx_begin_frame();
        gfx_wii_backdrop();
        gfx_wii_panel(92, 162, 456, 152, 16.0f);
        gfx_wii_rounded_rect(94, 164, 452, 34, 14.0f, WII_CYAN, WII_CYAN_DEEP);
        gfx_text_center(320, 175, 1.35f, WII_WHITE, "STARTING GAMECUBE DISC...");
        gfx_text_wii_clipped(116, 214, 408, 1.35f, WII_TEXT_DARK, g->name);

        char sub[112];
        snprintf(sub, sizeof(sub), "%s%s%s%s",
                 (disc_override && disc_override[0]) ? "Disc 2  |  " : "",
                 (relay_badge && relay_badge[0]) ? relay_badge : (g->has_profile ? "Per-Game Profile" : "Direct Autoboot"),
                 (merged.Config & NIN_CFG_BBA_EMU) ? " + BBA" : "",
                 (merged.Config & NIN_CFG_CHEATS)  ? " + Cheats" : "");
        gfx_text_wii_center(320, 254, 1.0f, WII_CYAN_DEEP, sub);
        gfx_text_wii_center(320, 282, 0.95f, WII_TEXT_MUTED, "Hold [R+Z+B+Down] in-game to return");
        gfx_end_frame();
    }

    nincfg_launch_nintendont(&merged, g, disc_override, prefs ? prefs->exit_target : 0,
                             false, lib, err_msg, err_sz);
}

/* Helper: find BBA games indices in library */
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

/* OG Wii On-Screen Keyboard layout (4 rows x 10 cols = 40 keys) */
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

    AppScreen screen = SCR_COVERFLOW;
    AppScreen edit_return_scr = SCR_ONLINE;
    FilterMode filt  = FILT_ALL;
    int sel_vidx     = 0;
    f32 cur_scroll   = 0.0f;
    u32 frame        = 0;
    int hold_frames  = 0;
    int set_row      = 0;
    int gopt_row     = 0;
    int disc_sel     = 0;

    /* Online / BBA Hub state */
    int  bba_list[32];
    int  bba_cnt      = collect_bba_games(lib, bba_list, 32);
    int  online_game  = 0;
    int  online_row   = 0;   /* 0=Game, 1=Relay, 2=RoomCode, 3=Slot/Nick, 4=Actions, 5..8=Rooms */
    int  online_act   = 0;   /* 0=Launch Relay, 1=Refresh Lobby, 2=Local BBA */
    int  online_slot  = 1;   /* 1=HOST (10.13.37.1), 2..4=GUEST */
    char room_code[8] = "KART";
    bool online_auto_refreshed = false;

    /* On-screen Wii Keyboard state */
    TextEditTarget edit_target = EDIT_NONE;
    char edit_buf[64] = "";
    int  edit_max     = 32;
    int  kb_idx       = 0;

    GameProfile edit_prof;
    profiles_defaults(&edit_prof);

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

        CoverDlStatus dl;
        covers_get_dl_status(&dl);
        OnlineStatus ost;
        online_get_status(&ost);

        /* ============================================================== */
        /* 1. MAIN 3D COVER FLOW SHELF (OG WII SYSTEM MENU AESTHETIC)     */
        /* ============================================================== */
        if (screen == SCR_COVERFLOW) {
            int prev_sel = sel_vidx;
            bool consumed_a = false;

            f32 tx = SAFE_X, ty = SAFE_Y, tw = SAFE_W;

            /* Top Filter Pills (6 OG Wii rounded tabs) */
            f32 fx0 = tx + 168.0f;
            f32 fw  = 49.0f;
            if (in.ir_valid && in.a) {
                for (int i = 0; i < FILT_COUNT; i++) {
                    if (pt_in(in.ir_x, in.ir_y, fx0 + (f32)i * (fw + 3.0f), ty + 2, fw, 24)) {
                        filt = (FilterMode)i;
                        rebuild_filter_view(lib, filt, &sel_vidx, &cur_scroll);
                        sound_play(SFX_SELECT);
                        consumed_a = true;
                        break;
                    }
                }
            }

            /* A-Z Quick-Jump Bar click */
            f32 az_y = ty + 32.0f;
            f32 az_cw = tw / 27.0f;
            if (in.ir_valid && in.a && !consumed_a && pt_in(in.ir_x, in.ir_y, tx, az_y - 2, tw, 22)) {
                int cidx = (int)((in.ir_x - tx) / az_cw);
                if (cidx >= 0 && cidx < 27 && s_view_cnt > 0) {
                    char target_ch = AZ_CHARS[cidx];
                    for (int i = 0; i < s_view_cnt; i++) {
                        char gl = games_first_letter(lib->items[s_view_idx[i]].name);
                        if (gl >= target_ch) { sel_vidx = i; break; }
                    }
                    sound_play(SFX_SLIDE);
                    consumed_a = true;
                }
            }

            /* Wiimote IR edge-glide scrolling */
            if (in.ir_valid && in.ir_y > 86.0f && in.ir_y < 334.0f && s_view_cnt > 1) {
                if (in.ir_x < 108.0f && (frame % 7) == 0 && sel_vidx > 0) sel_vidx--;
                else if (in.ir_x > SCREEN_W - 108.0f && (frame % 7) == 0 && sel_vidx < s_view_cnt - 1) sel_vidx++;
            }

            /* Bottom 6 OG Wii Quick Action Pills */
            f32 by = SAFE_Y + SAFE_H - 100.0f;
            f32 pill_y = by + 48.0f;
            f32 pill_w = (tw - 20.0f - 25.0f) / 6.0f;
            if (in.ir_valid && in.a && !consumed_a && pt_in(in.ir_x, in.ir_y, tx + 10, pill_y - 2, tw - 20, 26)) {
                int p = (int)((in.ir_x - (tx + 10)) / (pill_w + 5.0f));
                if (p == 0 && s_view_cnt > 0) {
                    const GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
                    if (g->has_disc2) { disc_sel = 0; screen = SCR_DISC_PICK; sound_play(SFX_SELECT); }
                    else launch_game_now(&ncfg, &prefs, lib, s_view_idx[sel_vidx], NULL, false, false, NULL, err_msg, sizeof(err_msg));
                    consumed_a = true;
                } else if (p == 1 && s_view_cnt > 0) {
                    const GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
                    covers_request_inspect(g);
                    insp_rot_y = 0.0f; insp_target_y = 180.0f; insp_rot_x = 4.0f;
                    insp_disc_out = 0.0f; insp_disc_show = true;
                    sound_play(SFX_FLIP);
                    screen = SCR_INSPECT;
                    consumed_a = true;
                } else if (p == 2) {
                    /* ONLINE / BBA HUB */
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
                    consumed_a = true;
                } else if (p == 3 && s_view_cnt > 0) {
                    profiles_toggle_favorite(lib, s_view_idx[sel_vidx]);
                    sound_play(SFX_FAV);
                    snprintf(toast_msg, sizeof(toast_msg), "%s Favorites",
                             lib->items[s_view_idx[sel_vidx]].is_favorite ? "Added to *" : "Removed from *");
                    toast_frames = 90;
                    if (filt == FILT_FAV) rebuild_filter_view(lib, filt, &sel_vidx, &cur_scroll);
                    consumed_a = true;
                } else if (p == 4 && s_view_cnt > 0) {
                    profiles_load(lib->items[s_view_idx[sel_vidx]].id, &edit_prof);
                    gopt_row = 0;
                    sound_play(SFX_SELECT);
                    screen = SCR_GAME_OPTS;
                    consumed_a = true;
                } else if (p == 5) {
                    set_row = 0;
                    sound_play(SFX_SELECT);
                    screen = SCR_SETTINGS;
                    consumed_a = true;
                }
            }

            /* Standard D-Pad / Stick navigation */
            if (in.left_down || in.right_down) {
                hold_frames = 0;
                if (in.left_down  && sel_vidx > 0) sel_vidx--;
                if (in.right_down && sel_vidx < s_view_cnt - 1) sel_vidx++;
                err_msg[0] = '\0';
            } else if (in.left_held || in.right_held) {
                hold_frames++;
                if (hold_frames >= 14 && (hold_frames % 4) == 0) {
                    if (in.left_held  && sel_vidx > 0) sel_vidx--;
                    if (in.right_held && sel_vidx < s_view_cnt - 1) sel_vidx++;
                }
            } else {
                hold_frames = 0;
            }

            /* D-Pad Up / Down = A-Z Letter Jump */
            if (in.up_down && s_view_cnt > 1) {
                char cur_l = games_first_letter(lib->items[s_view_idx[sel_vidx]].name);
                for (int i = sel_vidx - 1; i >= 0; i--) {
                    if (games_first_letter(lib->items[s_view_idx[i]].name) != cur_l) {
                        char prev_l = games_first_letter(lib->items[s_view_idx[i]].name);
                        while (i > 0 && games_first_letter(lib->items[s_view_idx[i - 1]].name) == prev_l) i--;
                        sel_vidx = i;
                        break;
                    }
                }
            } else if (in.down_down && s_view_cnt > 1) {
                char cur_l = games_first_letter(lib->items[s_view_idx[sel_vidx]].name);
                for (int i = sel_vidx + 1; i < s_view_cnt; i++) {
                    if (games_first_letter(lib->items[s_view_idx[i]].name) != cur_l) {
                        sel_vidx = i;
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
                filt = (FilterMode)((filt + 1) % FILT_COUNT);
                rebuild_filter_view(lib, filt, &sel_vidx, &cur_scroll);
                sound_play(SFX_SELECT);
                snprintf(toast_msg, sizeof(toast_msg), "Filter: %s (%d)", FILT_LABELS[filt], s_view_cnt);
                toast_frames = 80;
            } else if (in.one && s_view_cnt > 0) {
                profiles_load(lib->items[s_view_idx[sel_vidx]].id, &edit_prof);
                gopt_row = 0;
                sound_play(SFX_SELECT);
                screen = SCR_GAME_OPTS;
                continue;
            } else if (in.two) {
                /* [2] / [Y] = Open Nintendoesn't Online / BBA Multiplayer Hub! */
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

            if (sel_vidx != prev_sel) sound_play(SFX_SLIDE);

            cur_scroll += ((f32)sel_vidx - cur_scroll) * 0.22f;
            if (fabsf((f32)sel_vidx - cur_scroll) < 0.005f) cur_scroll = (f32)sel_vidx;
            if (s_view_cnt > 0) covers_update_focus(lib, s_view_idx, s_view_cnt, sel_vidx);

            /* RENDER OG WII COVER FLOW FRAME */
            gfx_begin_frame();
            gfx_wii_backdrop();
            draw_coverflow_3d(lib, cur_scroll, frame);

            /* Top OG Wii Brand Pill */
            gfx_wii_button(tx, ty, 162, 28, 12.0f, false, false, false);
            gfx_wii_circle_badge(tx + 12, ty + 14, 4.5f, WII_CYAN, WII_CYAN_DEEP);
            gfx_text_wii(tx + 22, ty + 10, 1.05f, WII_TEXT_DARK, "NINTENDOESN'T");
            gfx_text_wii(tx + 135, ty + 10, 0.95f, WII_CYAN_DEEP, "v3");

            /* Top Rounded Wii Filter Pills */
            for (int i = 0; i < FILT_COUNT; i++) {
                f32 bx = fx0 + (f32)i * (fw + 3.0f);
                bool active = (i == (int)filt);
                bool hov = in.ir_valid && pt_in(in.ir_x, in.ir_y, bx, ty + 2, fw, 24);
                gfx_wii_button(bx, ty + 2, fw, 24, 10.0f, active, hov, active && (i == FILT_BBA));
                gfx_text_wii_center(bx + fw * 0.5f, ty + 10, 0.95f,
                                    (active && i == FILT_BBA) ? WII_WHITE : (active ? WII_CYAN_DEEP : WII_TEXT_DARK),
                                    FILT_LABELS[i]);
            }

            /* Top Right Counter Pill */
            char cnt_s[24];
            snprintf(cnt_s, sizeof(cnt_s), "%02d/%02d", (s_view_cnt > 0) ? (sel_vidx + 1) : 0, s_view_cnt);
            gfx_wii_button(tx + tw - 66, ty + 2, 66, 24, 10.0f, false, false, false);
            gfx_text_wii_center(tx + tw - 33, ty + 10, 0.95f, WII_TEXT_MUTED, cnt_s);

            /* Frosted White Wii A-Z Quick-Jump Strip */
            gfx_wii_rounded_rect(tx, az_y, tw, 18, 9.0f, RGBA(255, 255, 255, 235), RGBA(232, 239, 247, 235));
            gfx_wii_rounded_outline(tx, az_y, tw, 18, 9.0f, 1.2f, RGBA(175, 192, 210, 235));
            char cur_letter = (s_view_cnt > 0) ? games_first_letter(lib->items[s_view_idx[sel_vidx]].name) : '\0';
            for (int i = 0; i < 27; i++) {
                f32 lx = tx + (f32)i * az_cw;
                char chs[2] = { AZ_CHARS[i], '\0' };
                bool is_cur = (AZ_CHARS[i] == cur_letter);
                bool hov = in.ir_valid && pt_in(in.ir_x, in.ir_y, lx, az_y, az_cw, 18);
                if (is_cur || hov) {
                    gfx_wii_rounded_rect(lx + 1, az_y + 1, az_cw - 2, 16, 6.0f,
                                         is_cur ? WII_CYAN : RGBA(185, 232, 252, 245),
                                         is_cur ? WII_CYAN_DEEP : RGBA(148, 216, 248, 245));
                }
                gfx_text_center(lx + az_cw * 0.5f, az_y + 5, 1.0f,
                                is_cur ? WII_WHITE : WII_TEXT_DARK, chs);
            }

            /* Status / Cover DL / Error / Toast Pill */
            if (dl.running || dl.status_msg[0]) {
                gfx_wii_rounded_rect(tx, az_y + 22, tw, 20, 10.0f, RGBA(230, 248, 255, 245), RGBA(205, 238, 252, 245));
                gfx_wii_rounded_outline(tx, az_y + 22, tw, 20, 10.0f, 1.5f, WII_CYAN);
                gfx_text_wii_clipped(tx + 10, az_y + 28, tw - 20, 0.95f, WII_CYAN_DEEP, dl.status_msg);
            } else if (err_msg[0]) {
                gfx_wii_rounded_rect(tx, az_y + 22, tw, 22, 10.0f, RGBA(255, 236, 238, 248), RGBA(252, 212, 216, 248));
                gfx_wii_rounded_outline(tx, az_y + 22, tw, 22, 10.0f, 1.5f, WII_RED_ERR);
                gfx_text_wii_clipped(tx + 10, az_y + 29, tw - 20, 0.95f, WII_RED_ERR, err_msg);
            } else if (toast_frames > 0) {
                gfx_wii_rounded_rect(tx + 82, az_y + 22, tw - 164, 22, 11.0f, RGBA(230, 252, 242, 248), RGBA(200, 242, 226, 248));
                gfx_wii_rounded_outline(tx + 82, az_y + 22, tw - 164, 22, 11.0f, 1.5f, WII_GREEN_OK);
                gfx_text_wii_center(320, az_y + 29, 0.95f, WII_GREEN_OK, toast_msg);
            }

            /* OG Wii Bottom Curved Tray & Selected Game Glass Plaque */
            gfx_wii_panel(tx, by, tw, 76, 14.0f);

            if (s_view_cnt > 0) {
                const GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
                char title[84];
                snprintf(title, sizeof(title), "%s%s", g->is_favorite ? "* " : "", g->name);
                f32 sc = (gfx_text_width(1.38f, title) <= tw - 24) ? 1.38f : 1.12f;
                f32 ttw = gfx_text_width(sc, title);
                f32 ttx = (ttw < tw - 20) ? (tx + (tw - ttw) * 0.5f) : (tx + 10.0f);
                gfx_text_wii_clipped(ttx, by + 8, tw - 20, sc,
                                     g->is_favorite ? WII_CYAN_DEEP : WII_TEXT_DARK, title);

                char meta[120];
                snprintf(meta, sizeof(meta), "[%.6s] %s | %s%s%s%s%s%s",
                         g->id, games_region_str(g->region), games_format_str(g->fmt),
                         (g->bba_mode == 1) ? " [BBA LAN]" : ((g->bba_mode == 2) ? " [BBA NET]" : ""),
                         g->has_disc2   ? " [2 DISCS]" : "",
                         g->has_save    ? " [MEM]"     : "",
                         g->has_cheat   ? " [GCT]"     : "",
                         g->has_profile ? " [CUSTOM]"  : "");
                gfx_text_wii_center(320, by + 28, 0.95f,
                                    (g->bba_mode > 0) ? WII_CYAN_DEEP : WII_TEXT_MUTED, meta);

                /* 6 Glossy OG Wii Pill Action Buttons */
                const char *plbls[6] = { "[A] PLAY", "[+] 3D", "[2] ONLINE", g->is_favorite ? "* UNFAV" : "* FAV", "[1] GAME", "[B] WII" };
                for (int i = 0; i < 6; i++) {
                    f32 px = tx + 10.0f + (f32)i * (pill_w + 5.0f);
                    bool hov = in.ir_valid && pt_in(in.ir_x, in.ir_y, px, pill_y, pill_w, 22);
                    bool is_primary = (i == 0);
                    bool is_online  = (i == 2 && g->bba_mode > 0);
                    gfx_wii_button(px, pill_y, pill_w, 22, 11.0f, is_online, hov, is_primary);
                    if (is_primary) {
                        gfx_text_center(px + pill_w * 0.5f, pill_y + 7, 0.92f, WII_WHITE, plbls[i]);
                    } else {
                        gfx_text_wii_center(px + pill_w * 0.5f, pill_y + 7, 0.92f,
                                            is_online ? WII_CYAN_DEEP : WII_TEXT_DARK, plbls[i]);
                    }
                }
            } else {
                gfx_text_wii_center(320, by + 30, 1.15f, WII_AMBER, "NO GAMES IN THIS FILTER (Press [-])");
            }

            /* OG Wii Metallic Silver Footer Hint Bar */
            f32 cy = SAFE_Y + SAFE_H - 20;
            gfx_wii_rounded_rect(tx, cy, tw, 20, 10.0f, RGBA(232, 238, 246, 240), RGBA(210, 220, 232, 240));
            gfx_wii_rounded_outline(tx, cy, tw, 20, 10.0f, 1.2f, RGBA(155, 178, 202, 235));
            gfx_text_wii_center(320, cy + 6, 0.95f, WII_TEXT_DARK,
                                "[</>]Slide [U/D]A-Z [+]3D [1]Game [2]Online [-]Filt [HOME]");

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
                screen = SCR_COVERFLOW;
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
            gfx_wii_backdrop();

            f32 shift_x = -insp_disc_out * 0.34f;
            gfx_draw_3d_case_inspect(shift_x, 0.12f, -3.55f, insp_rot_y, insp_rot_x, 1.08f,
                                     front_tex, full_tex, disc_tex, insp_disc_out, insp_disc_spin,
                                     RGBA(110, 128, 152, 255));

            f32 tx = SAFE_X, ty = SAFE_Y, tw = SAFE_W;
            gfx_wii_panel(tx, ty, tw, 28, 12.0f);
            gfx_text_wii(tx + 12, ty + 10, 1.05f, WII_CYAN_DEEP, "3D CASE INSPECT");
            gfx_text_wii_clipped(tx + 168, ty + 10, tw - 180, 0.95f, WII_TEXT_MUTED,
                                 ist.status_msg[0] ? ist.status_msg : g->name);

            f32 by = SAFE_Y + SAFE_H - 78;
            gfx_wii_panel(tx, by, tw, 54, 12.0f);
            gfx_text_wii_center(320, by + 10, 1.2f, WII_TEXT_DARK, g->name);
            char det[120];
            snprintf(det, sizeof(det), "ID:%.6s | %s | %s | Discs:%d | Save:%s | BBA:%s | Plays:%u",
                     g->id, games_region_str(g->region), games_format_str(g->fmt),
                     g->has_disc2 ? 2 : 1,
                     g->has_save ? "YES" : "NO",
                     (g->bba_mode == 1) ? "LAN" : ((g->bba_mode == 2) ? "NET" : "NO"),
                     (unsigned)g->play_count);
            gfx_text_wii_center(320, by + 32, 0.92f, WII_TEXT_MUTED, det);

            f32 cy = SAFE_Y + SAFE_H - 20;
            gfx_wii_rounded_rect(tx, cy, tw, 20, 10.0f, RGBA(232, 238, 246, 240), RGBA(210, 220, 232, 240));
            gfx_text_wii_center(320, cy + 6, 0.95f, WII_TEXT_DARK,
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
            if (in.b) { sound_play(SFX_BACK); screen = SCR_COVERFLOW; continue; }

            f32 px = 148, py = 132, pw = 344, ph = 216;
            if (in.ir_valid) {
                for (int i = 0; i < 3; i++) {
                    if (pt_in(in.ir_x, in.ir_y, px + 24, py + 78 + i * 40, pw - 48, 34)) disc_sel = i;
                }
            }

            if (in.a) {
                if (disc_sel == 0) launch_game_now(&ncfg, &prefs, lib, s_view_idx[sel_vidx], NULL, false, false, NULL, err_msg, sizeof(err_msg));
                else if (disc_sel == 1) launch_game_now(&ncfg, &prefs, lib, s_view_idx[sel_vidx], g->nin_path_disc2, false, false, NULL, err_msg, sizeof(err_msg));
                screen = SCR_COVERFLOW;
                continue;
            }

            gfx_begin_frame();
            gfx_wii_backdrop();
            draw_coverflow_3d(lib, cur_scroll, frame);
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(220, 230, 242, 165));

            gfx_wii_panel(px, py, pw, ph, 16.0f);
            gfx_wii_rounded_rect(px + 2, py + 2, pw - 4, 34, 14.0f, WII_CYAN, WII_CYAN_DEEP);
            gfx_text_center(320, py + 13, 1.3f, WII_WHITE, "SELECT DISC");
            gfx_text_wii_clipped(px + 18, py + 48, pw - 36, 1.0f, WII_TEXT_DARK, g->name);

            const char *dlbls[3] = { "LAUNCH DISC 1", "LAUNCH DISC 2", "CANCEL" };
            for (int i = 0; i < 3; i++) {
                f32 ry = py + 78 + (f32)i * 40;
                bool sel = (i == disc_sel);
                gfx_wii_button(px + 24, ry, pw - 48, 34, 14.0f, sel, sel, sel && i < 2);
                if (sel && i < 2) gfx_text_center(320, ry + 12, 1.1f, WII_WHITE, dlbls[i]);
                else gfx_text_wii_center(320, ry + 12, 1.1f, sel ? WII_CYAN_DEEP : WII_TEXT_DARK, dlbls[i]);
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
            const int GOPT_ROWS = 14;

            if (in.up_down)   { gopt_row = (gopt_row + GOPT_ROWS - 1) % GOPT_ROWS; sound_play(SFX_SLIDE); }
            if (in.down_down) { gopt_row = (gopt_row + 1) % GOPT_ROWS; sound_play(SFX_SLIDE); }

            f32 px = 48, py = 20, pw = 544, ph = 440;
            f32 ry0 = py + 42;
            bool ir_click = false;
            if (in.ir_valid) {
                for (int r = 0; r < GOPT_ROWS; r++) {
                    if (pt_in(in.ir_x, in.ir_y, px + 14, ry0 + (f32)r * 26.0f, pw - 28, 24)) {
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
                    case 13:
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
                screen = SCR_COVERFLOW;
                continue;
            }

            gfx_begin_frame();
            gfx_wii_backdrop();
            draw_coverflow_3d(lib, cur_scroll, frame);
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(220, 230, 242, 165));

            gfx_wii_panel(px, py, pw, ph, 14.0f);
            gfx_wii_rounded_rect(px + 2, py + 2, pw - 4, 32, 12.0f, WII_CYAN, WII_CYAN_DEEP);

            char hdr[84];
            snprintf(hdr, sizeof(hdr), "GAME PROFILE [%.6s]: %.30s", g->id, g->name);
            gfx_text_clipped(px + 14, py + 12, pw - 28, 1.15f, WII_WHITE, hdr);

            char cheat_lbl[40], action_lbl[48], ipl_lbl[40];
            snprintf(cheat_lbl, sizeof(cheat_lbl), "OCARINA CHEATS (%s)", g->has_cheat ? "GCT OK" : "NO GCT");
            if (online_has_builtin_cheat(g->id)) {
                snprintf(action_lbl, sizeof(action_lbl), "INSTALL BBA HELPER CHEAT (1080/PSO)");
            } else {
                snprintf(action_lbl, sizeof(action_lbl), "BACKUP SAVE -> SD (%s)", g->has_save ? "FOUND" : "NONE");
            }
            snprintf(ipl_lbl, sizeof(ipl_lbl), "GC BIOS INTRO (%s)", lib->has_ipl_bios ? "IPL OK" : "NO IPL");

            const char *glabels[14] = {
                "STAR AS FAVORITE (*)",
                "VIDEO MODE OVERRIDE",
                "SHARP CRT (DEFLICKER OFF)",
                "VIDEO WIDTH (CRT SCALE)",
                "FORCE WIDESCREEN (16:9)",
                ipl_lbl,
                "NATIVE CONTROL (GC PORTS)",
                "MEMORY CARD EMULATION",
                "MEMCARD MULTI (SHARED)",
                "BBA EMULATION (LAN / ONLINE)",
                "BBA WII NETWORK PROFILE",
                cheat_lbl,
                action_lbl,
                "RESET GAME TO GLOBAL DEFAULTS"
            };

            for (int r = 0; r < GOPT_ROWS; r++) {
                f32 ry = ry0 + (f32)r * 26.0f;
                bool sel = (r == gopt_row);
                gfx_wii_button(px + 14, ry, pw - 28, 24, 9.0f, sel, sel, sel && r == 12);
                if (sel && r == 12) {
                    gfx_text(px + 24, ry + 8, 0.95f, WII_WHITE, glabels[r]);
                } else {
                    gfx_text_wii(px + 24, ry + 8, 0.95f, sel ? WII_CYAN_DEEP : WII_TEXT_DARK, glabels[r]);
                }

                const char *val = "";
                bool custom = false;
                if (r == 0)       { val = g->is_favorite ? "* YES" : "NO"; custom = g->is_favorite; }
                else if (r == 1)  { val = vovr_label(edit_prof.video_mode); custom = (edit_prof.video_mode != VOVR_GLOBAL); }
                else if (r == 2)  { val = tri_label(edit_prof.deflicker, "SHARP ON", "OFF"); custom = (edit_prof.deflicker != OVR_GLOBAL); }
                else if (r == 3)  { val = width_label(edit_prof.video_scale); custom = (edit_prof.video_scale >= 0); }
                else if (r == 4)  { val = tri_label(edit_prof.widescreen, "ON", "OFF"); custom = (edit_prof.widescreen != OVR_GLOBAL); }
                else if (r == 5)  { val = tri_label(edit_prof.skip_ipl, "SKIP", "PLAY INTRO"); custom = (edit_prof.skip_ipl != OVR_GLOBAL); }
                else if (r == 6)  { val = tri_label(edit_prof.native_si, "ON", "OFF"); custom = (edit_prof.native_si != OVR_GLOBAL); }
                else if (r == 7)  { val = tri_label(edit_prof.memcard_emu, "ON", "OFF"); custom = (edit_prof.memcard_emu != OVR_GLOBAL); }
                else if (r == 8)  { val = tri_label(edit_prof.memcard_multi, "ON", "OFF"); custom = (edit_prof.memcard_multi != OVR_GLOBAL); }
                else if (r == 9)  { val = tri_label(edit_prof.bba_emu, "ON", "OFF"); custom = (edit_prof.bba_emu != OVR_GLOBAL); }
                else if (r == 10) { val = net_prof_label(edit_prof.bba_profile, true); custom = (edit_prof.bba_profile >= 0); }
                else if (r == 11) { val = tri_label(edit_prof.cheats, "ON", "OFF"); custom = (edit_prof.cheats != OVR_GLOBAL); }
                else if (r == 12 && !online_has_builtin_cheat(g->id) && g->has_save) {
                    static char sb[24];
                    snprintf(sb, sizeof(sb), "%u KB", (unsigned)g->save_kb);
                    val = sb; custom = true;
                }

                if (val[0]) {
                    f32 vw = gfx_text_width(0.95f, val);
                    gfx_text_wii(px + pw - vw - 24, ry + 8, 0.95f,
                                 custom ? WII_GREEN_OK : WII_TEXT_MUTED, val);
                }
            }

            if (toast_frames > 0) {
                gfx_text_wii_center(320, py + ph - 30, 0.95f, WII_GREEN_OK, toast_msg);
            }
            gfx_text_wii_center(320, py + ph - 15, 0.92f, WII_TEXT_MUTED,
                                "[U/D] Select   [A/L/R] Change   [B/1] Save Profile & Back");
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 5. GLOBAL WII & NINTENDOESN'T SETTINGS                         */
        /* ============================================================== */
        if (screen == SCR_SETTINGS) {
            const int NUM_ROWS = 15;
            if (in.up_down)   { set_row = (set_row + NUM_ROWS - 1) % NUM_ROWS; sound_play(SFX_SLIDE); }
            if (in.down_down) { set_row = (set_row + 1) % NUM_ROWS; sound_play(SFX_SLIDE); }

            f32 px = 48, py = 18, pw = 544, ph = 444;
            f32 ry0 = py + 38;
            bool ir_click = false;
            if (in.ir_valid) {
                for (int r = 0; r < NUM_ROWS; r++) {
                    if (pt_in(in.ir_x, in.ir_y, px + 14, ry0 + (f32)r * 24.8f, pw - 28, 23)) {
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
                    case 0: {
                        StorageDev next = (lib->active_dev == DEV_SD) ? DEV_USB : DEV_SD;
                        games_scan(lib, next);
                        covers_clear_cache();
                        rebuild_filter_view(lib, filt, &sel_vidx, &cur_scroll);
                        if (next == DEV_USB) ncfg.Config |= NIN_CFG_USB;
                        else                 ncfg.Config &= ~NIN_CFG_USB;
                        break;
                    }
                    case 1: ncfg.Config ^= NIN_CFG_MEMCARDEMU; break;
                    case 2: ncfg.Config ^= NIN_CFG_MC_MULTI; break;
                    case 3: ncfg.MemCardBlocks = (u8)((ncfg.MemCardBlocks + (dir < 0 ? 5 : 1)) % 6); break;
                    case 4: ncfg.VideoMode ^= NIN_VID_FORCE_DF; break;
                    case 5: ncfg.VideoScale = (signed char)next_width_val(ncfg.VideoScale, false, dir); break;
                    case 6: ncfg.Config ^= NIN_CFG_FORCE_WIDE; break;
                    case 7: ncfg.Config ^= NIN_CFG_SKIP_IPL; break;
                    case 8: ncfg.Config ^= NIN_CFG_NATIVE_SI; break;
                    case 9: ncfg.Config ^= NIN_CFG_BBA_EMU; break;
                    case 10: ncfg.NetworkProfile = (u8)((ncfg.NetworkProfile + (dir < 0 ? 2 : 1)) % 3); break;
                    case 11:
                        prefs.sfx_enabled = !prefs.sfx_enabled;
                        prefs.ambient_bgm = prefs.sfx_enabled;
                        sound_set_options(prefs.sfx_enabled, prefs.ambient_bgm);
                        prefs_save(&prefs);
                        break;
                    case 12:
                        prefs.exit_target = (prefs.exit_target + (dir < 0 ? 2 : 1)) % 3;
                        prefs_save(&prefs);
                        break;
                    case 13:
                        if (in.a || ir_click) {
                            covers_start_download_all(lib);
                            nincfg_save(&ncfg, lib->active_dev == DEV_USB);
                            screen = SCR_COVERFLOW;
                            continue;
                        }
                        break;
                    case 14:
                        if (in.a || ir_click) {
                            profiles_backup_all_saves(lib->active_dev == DEV_USB, toast_msg, sizeof(toast_msg));
                            toast_frames = 150;
                        }
                        break;
                }
            }

            if (in.b) {
                nincfg_save(&ncfg, lib->active_dev == DEV_USB);
                prefs_save(&prefs);
                sound_play(SFX_BACK);
                screen = SCR_COVERFLOW;
                continue;
            }

            gfx_begin_frame();
            gfx_wii_backdrop();
            draw_coverflow_3d(lib, cur_scroll, frame);
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(220, 230, 242, 165));

            gfx_wii_panel(px, py, pw, ph, 14.0f);
            gfx_wii_rounded_rect(px + 2, py + 2, pw - 4, 30, 12.0f, WII_CYAN, WII_CYAN_DEEP);
            gfx_text_center(320, py + 11, 1.2f, WII_WHITE, "NINTENDOESN'T WII OPTIONS");

            char ipl_row[48];
            snprintf(ipl_row, sizeof(ipl_row), "GAMECUBE BIOS INTRO (%s)",
                     lib->has_ipl_bios ? "ipl.bin OK" : "No ipl.bin");

            const char *labels[15] = {
                "GAME STORAGE DEVICE",
                "MEMORY CARD EMULATION",
                "MEMCARD MULTI (SHARED)",
                "MEMCARD BLOCK SIZE",
                "CRT SHARP MODE (DEFLICKER OFF)",
                "VIDEO WIDTH (CRT SCALE)",
                "FORCE WIDESCREEN (16:9)",
                ipl_row,
                "NATIVE CONTROL (GC PORTS)",
                "BBA EMULATION (LAN / ONLINE)",
                "BBA WII NETWORK PROFILE",
                "MENU SFX & AMBIENT PAD",
                "IN-GAME EXIT RETURN TARGET",
                "DOWNLOAD MISSING COVERS (GAMETDB)",
                "BACKUP ALL SAVES -> SD:/saves_backup"
            };

            for (int r = 0; r < NUM_ROWS; r++) {
                f32 ry = ry0 + (f32)r * 24.8f;
                bool sel = (r == set_row);
                bool is_btn = (r >= 13);
                gfx_wii_button(px + 14, ry, pw - 28, 22.5f, 9.0f, sel, sel, sel && is_btn);
                if (sel && is_btn) {
                    gfx_text(px + 24, ry + 7, 0.94f, WII_WHITE, labels[r]);
                } else {
                    gfx_text_wii(px + 24, ry + 7, 0.94f, sel ? WII_CYAN_DEEP : WII_TEXT_DARK, labels[r]);
                }

                if (r < 13) {
                    const char *val = "OFF";
                    bool is_on = false;
                    if (r == 0)       { val = (lib->active_dev == DEV_USB) ? "USB DRIVE" : "SD CARD"; is_on = true; }
                    else if (r == 1)  { is_on = (ncfg.Config & NIN_CFG_MEMCARDEMU) != 0; val = is_on ? "ON" : "OFF"; }
                    else if (r == 2)  { is_on = (ncfg.Config & NIN_CFG_MC_MULTI) != 0;   val = is_on ? "ON" : "OFF"; }
                    else if (r == 3)  { is_on = true; val = mc_size_label(ncfg.MemCardBlocks); }
                    else if (r == 4)  { is_on = (ncfg.VideoMode & NIN_VID_FORCE_DF) != 0; val = is_on ? "SHARP ON" : "OFF"; }
                    else if (r == 5)  { is_on = (ncfg.VideoScale > 0); val = width_label(ncfg.VideoScale); }
                    else if (r == 6)  { is_on = (ncfg.Config & NIN_CFG_FORCE_WIDE) != 0; val = is_on ? "ON" : "OFF"; }
                    else if (r == 7)  { is_on = (ncfg.Config & NIN_CFG_SKIP_IPL) == 0;   val = is_on ? "PLAY INTRO" : "SKIP"; }
                    else if (r == 8)  { is_on = (ncfg.Config & NIN_CFG_NATIVE_SI) != 0;  val = is_on ? "ON" : "OFF"; }
                    else if (r == 9)  { is_on = (ncfg.Config & NIN_CFG_BBA_EMU) != 0;    val = is_on ? "ON" : "OFF"; }
                    else if (r == 10) { is_on = true; val = net_prof_label(ncfg.NetworkProfile, false); }
                    else if (r == 11) { is_on = prefs.sfx_enabled; val = is_on ? "ON" : "MUTED"; }
                    else if (r == 12) { is_on = (prefs.exit_target != EXIT_HBC); val = exit_target_label(prefs.exit_target); }

                    f32 vw = gfx_text_width(0.94f, val);
                    gfx_text_wii(px + pw - vw - 24, ry + 7, 0.94f,
                                 is_on ? WII_GREEN_OK : WII_TEXT_MUTED, val);
                }
            }

            if (toast_frames > 0) {
                gfx_text_wii_center(320, py + ph - 28, 0.92f, WII_GREEN_OK, toast_msg);
            }
            gfx_text_wii_center(320, py + ph - 14, 0.92f, WII_TEXT_MUTED,
                                "[U/D] Select   [A/L/R] Toggle   [B] Save & Return");
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 6. NINTENDOESN'T ONLINE / BBA MULTIPLAYER HUB (OG WII WFC)     */
        /* ============================================================== */
        if (screen == SCR_ONLINE) {
            if (in.b) {
                prefs_save(&prefs);
                sound_play(SFX_BACK);
                screen = SCR_COVERFLOW;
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
                /* 3 Action buttons on row 4 */
                f32 ay = ry0 + 4 * 32.0f + 4.0f;
                f32 aw = (pw - 32.0f - 16.0f) / 3.0f;
                for (int a = 0; a < 3; a++) {
                    if (pt_in(in.ir_x, in.ir_y, px + 16 + (f32)a * (aw + 8.0f), ay, aw, 30)) {
                        online_row = 4;
                        online_act = a;
                        if (in.a) ir_click = true;
                    }
                }
                /* Live room list rows 5..8 */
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
                        /* LAUNCH VIA BRIDGELESS UDP RELAY */
                        if (bba_cnt <= 0) {
                            snprintf(toast_msg, sizeof(toast_msg), "No BBA game found (MKDD/Kirby/1080/PSO)");
                            toast_frames = 140;
                        } else {
                            int gidx = bba_list[online_game];
                            const GameEntry *bg = &lib->items[gidx];
                            if (bg->bba_mode == 1) {
                                /* Register in lobby (best-effort) + write relay.bin for ARM kernel! */
                                if (online_slot == 1) online_req_create(&prefs, bg, room_code);
                                else online_req_join(&prefs, room_code);
                                {
                                    /* Use the lobby's slot so two Wiis never share a virtual IP */
                                    int srv_slot = 0;
                                    if (online_wait_join(online_last_request_seq(), 6000, &srv_slot) && srv_slot >= 1)
                                        online_slot = srv_slot;
                                }

                                char rerr[96] = "";
                                if (online_write_relay_cfg(prefs.relay_host, prefs.relay_port,
                                                           room_code, online_slot, bg->id,
                                                           lib->usb_mounted, rerr, sizeof(rerr))) {
                                    char badge[64];
                                    snprintf(badge, sizeof(badge), "Relay Room %.4s (10.13.37.%d)", room_code, online_slot);
                                    launch_game_now(&ncfg, &prefs, lib, gidx, NULL, true, true, badge, err_msg, sizeof(err_msg));
                                } else {
                                    snprintf(toast_msg, sizeof(toast_msg), "%s", rerr);
                                    toast_frames = 160;
                                }
                            } else {
                                /* PSO / Homeland connect directly via DNS/IP -> standard BBA mode */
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
                    /* Find matching game on user's SD/USB */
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
                        {
                            int srv_slot = 0;
                            if (online_wait_join(online_last_request_seq(), 6000, &srv_slot) && srv_slot >= 1)
                                online_slot = srv_slot;
                        }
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

            /* RENDER OG WII ONLINE / BBA HUB */
            gfx_begin_frame();
            gfx_wii_backdrop();
            draw_coverflow_3d(lib, cur_scroll, frame);
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(220, 232, 245, 185));

            gfx_wii_panel(px, py, pw, ph, 16.0f);
            gfx_wii_rounded_rect(px + 2, py + 2, pw - 4, 34, 14.0f, WII_CYAN, WII_CYAN_DEEP);
            gfx_text(px + 16, py + 13, 1.18f, WII_WHITE, "NINTENDOESN'T ONLINE  (BBA HUB)");
            char ip_pill[40];
            snprintf(ip_pill, sizeof(ip_pill), "%s", ost.wifi_ready ? ost.local_ip : "WII WI-FI");
            gfx_text(px + pw - gfx_text_width(0.95f, ip_pill) - 16, py + 14, 0.95f, RGBA(220, 248, 255, 255), ip_pill);

            /* Live Lobby Status Strip */
            gfx_wii_rounded_rect(px + 16, py + 39, pw - 32, 16, 8.0f, RGBA(234, 247, 255, 245), RGBA(214, 240, 252, 245));
            gfx_text_wii_clipped(px + 24, py + 43, pw - 48, 0.88f, WII_CYAN_DEEP, ost.status_msg);

            /* Row 0: Selected BBA Game */
            gfx_wii_button(px + 16, ry0, pw - 32, 28, 10.0f, online_row == 0, online_row == 0, false);
            gfx_text_wii(px + 26, ry0 + 10, 0.95f, WII_TEXT_MUTED, "BBA GAME [L/R]:");
            if (bba_cnt > 0) {
                const GameEntry *bg = &lib->items[bba_list[online_game]];
                char gdisp[48];
                snprintf(gdisp, sizeof(gdisp), "%.28s [%s]", bg->name, (bg->bba_mode == 1) ? "LAN" : "NET");
                gfx_text_wii_clipped(px + 162, ry0 + 10, pw - 190, 0.98f, WII_CYAN_DEEP, gdisp);
            } else {
                gfx_text_wii(px + 162, ry0 + 10, 0.95f, WII_AMBER, "No BBA titles on SD/USB");
            }

            /* Row 1: Relay Server Host */
            f32 r1y = ry0 + 32.0f;
            gfx_wii_button(px + 16, r1y, pw - 32, 28, 10.0f, online_row == 1, online_row == 1, false);
            gfx_text_wii(px + 26, r1y + 10, 0.95f, WII_TEXT_MUTED, "RELAY SERVER [A]:");
            char sdisp[64];
            snprintf(sdisp, sizeof(sdisp), "%.34s:%u", prefs.relay_host, (unsigned)prefs.relay_port);
            gfx_text_wii_clipped(px + 178, r1y + 10, pw - 204, 0.95f, WII_TEXT_DARK, sdisp);

            /* Row 2: 4-Letter Room Code */
            f32 r2y = ry0 + 64.0f;
            gfx_wii_button(px + 16, r2y, pw - 32, 28, 10.0f, online_row == 2, online_row == 2, false);
            gfx_text_wii(px + 26, r2y + 10, 0.95f, WII_TEXT_MUTED, "ROOM CODE [A/1]:");
            char cdisp[48];
            snprintf(cdisp, sizeof(cdisp), "%.4s   (Press [1] for Random)", room_code);
            gfx_text_wii(px + 178, r2y + 10, 1.0f, WII_CYAN_DEEP, cdisp);

            /* Row 3: Virtual LAN Slot & Nickname */
            f32 r3y = ry0 + 96.0f;
            gfx_wii_button(px + 16, r3y, pw - 32, 28, 10.0f, online_row == 3, online_row == 3, false);
            gfx_text_wii(px + 26, r3y + 10, 0.95f, WII_TEXT_MUTED, "ROLE [L/R] / NICK [A]:");
            char ndisp[56];
            snprintf(ndisp, sizeof(ndisp), "%s (10.13.37.%d) | %s",
                     (online_slot == 1) ? "HOST" : "GUEST", online_slot, prefs.nickname);
            gfx_text_wii_clipped(px + 206, r3y + 10, pw - 232, 0.94f, WII_GREEN_OK, ndisp);

            /* Row 4: 3 Big Glossy OG Wii Action Buttons */
            f32 ay = ry0 + 132.0f;
            f32 aw = (pw - 32.0f - 16.0f) / 3.0f;
            const char *albls[3] = { "LAUNCH VIA RELAY", "REFRESH LOBBY", "LOCAL LAN / PSO" };
            for (int a = 0; a < 3; a++) {
                f32 ax = px + 16.0f + (f32)a * (aw + 8.0f);
                bool sel = (online_row == 4 && online_act == a);
                gfx_wii_button(ax, ay, aw, 30, 13.0f, sel, sel, (a == 0));
                if (a == 0) gfx_text_center(ax + aw * 0.5f, ay + 11, 0.92f, WII_WHITE, albls[a]);
                else gfx_text_wii_center(ax + aw * 0.5f, ay + 11, 0.92f, sel ? WII_CYAN_DEEP : WII_TEXT_DARK, albls[a]);
            }

            /* Live Lobby Rooms Browser */
            f32 lhdr_y = ay + 38.0f;
            gfx_text_wii(px + 18, lhdr_y, 0.95f, WII_CYAN_DEEP, "LIVE LOBBY ROOMS (Click or Press [A] to Join & Play):");

            f32 lry0 = lhdr_y + 16.0f;
            if (ost.room_count == 0) {
                gfx_wii_rounded_rect(px + 16, lry0, pw - 32, 92, 10.0f, RGBA(242, 246, 252, 240), RGBA(230, 237, 246, 240));
                gfx_wii_rounded_outline(px + 16, lry0, pw - 32, 92, 10.0f, 1.2f, RGBA(182, 198, 214, 220));
                gfx_text_wii_center(320, lry0 + 20, 0.95f, WII_TEXT_MUTED, "No public rooms listed yet.");
                gfx_text_wii_center(320, lry0 + 42, 0.90f, WII_TEXT_DARK, "Pick a 4-letter Room Code above & press LAUNCH VIA RELAY!");
                gfx_text_wii_center(320, lry0 + 62, 0.88f, WII_CYAN_DEEP, "Host uses Slot 1 (10.13.37.1) | Friends use Slot 2..4");
            } else {
                int shown = (ost.room_count > 4) ? 4 : ost.room_count;
                for (int k = 0; k < shown; k++) {
                    const OnlineRoom *rm = &ost.rooms[k];
                    f32 lry = lry0 + (f32)k * 29.0f;
                    bool sel = (online_row == 5 + k);
                    gfx_wii_button(px + 16, lry, pw - 32, 26, 9.0f, sel, sel, false);
                    char rline[96];
                    snprintf(rline, sizeof(rline), "[%.4s]  %.24s  | Host: %.12s  (%d/%d)",
                             rm->code, rm->game_name, rm->host_nick, rm->players, rm->max_players);
                    gfx_text_wii_clipped(px + 26, lry + 9, pw - 52, 0.92f, sel ? WII_CYAN_DEEP : WII_TEXT_DARK, rline);
                }
            }

            if (toast_frames > 0) {
                gfx_text_wii_center(320, py + ph - 32, 0.92f, WII_AMBER, toast_msg);
            }
            gfx_text_wii_center(320, py + ph - 16, 0.88f, WII_TEXT_MUTED,
                                "MKDD/Kirby/1080: Enter LAN Mode in-game  |  PSO: DHCP Auto + Server DNS  |  [B] Back");
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 7. OG WII ON-SCREEN KEYBOARD MODAL                             */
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
                /* Backspace if non-empty, else cancel */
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
            gfx_wii_backdrop();
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(216, 228, 242, 180));

            gfx_wii_panel(px, py, pw, ph, 16.0f);
            gfx_wii_rounded_rect(px + 2, py + 2, pw - 4, 30, 14.0f, WII_CYAN, WII_CYAN_DEEP);
            const char *kt = (edit_target == EDIT_RELAY_HOST) ? "ENTER RELAY SERVER IP / HOST"
                           : (edit_target == EDIT_ROOM_CODE)  ? "ENTER 4-LETTER ROOM CODE"
                           : "ENTER WII NICKNAME";
            gfx_text_center(320, py + 11, 1.05f, WII_WHITE, kt);

            /* Input text box */
            gfx_wii_rounded_rect(px + 18, py + 40, pw - 36, 32, 10.0f, WII_WHITE, RGBA(242, 247, 252, 255));
            gfx_wii_rounded_outline(px + 18, py + 40, pw - 36, 32, 10.0f, 2.0f, WII_CYAN);
            char show_buf[72];
            snprintf(show_buf, sizeof(show_buf), "%s_", edit_buf);
            gfx_text_wii(px + 28, py + 50, 1.25f, WII_TEXT_DARK, show_buf);

            for (int i = 0; i < 40; i++) {
                f32 kx = gx0 + (f32)(i % 10) * (kw + kgap);
                f32 ky = gy0 + (f32)(i / 10) * (kh + 4.0f);
                bool sel = (i == kb_idx);
                bool is_ok = (i == 39);
                gfx_wii_button(kx, ky, kw, kh, 8.0f, sel, sel, is_ok);
                if (is_ok) gfx_text_center(kx + kw * 0.5f, ky + 14, 1.05f, WII_WHITE, KB_KEYS[i]);
                else gfx_text_wii_center(kx + kw * 0.5f, ky + 14, 1.1f, sel ? WII_CYAN_DEEP : WII_TEXT_DARK, KB_KEYS[i]);
            }

            gfx_text_wii_center(320, py + ph - 16, 0.9f, WII_TEXT_MUTED,
                                "[A] Type   [B] Backspace   [+] Save & Done");
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
        }
    }

    sound_shutdown();
    online_shutdown();
    covers_shutdown();
    games_unmount_storage(lib);
    free(lib);
}
