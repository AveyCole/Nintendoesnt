#include "ui.h"
#include "gfx.h"
#include "games.h"
#include "covers.h"
#include "nincfg.h"
#include "profiles.h"
#include "sound.h"

#include <gccore.h>
#include <wiiuse/wpad.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    SCR_COVERFLOW = 0,
    SCR_INSPECT,
    SCR_GAME_OPTS,
    SCR_SETTINGS,
    SCR_DISC_PICK
} AppScreen;

typedef enum {
    FILT_ALL = 0,
    FILT_FAV,
    FILT_RECENT,
    FILT_MULTIDISC,
    FILT_SAVES,
    FILT_COUNT
} FilterMode;

static const char *FILT_LABELS[FILT_COUNT] = {
    "ALL", "*FAV", "RECENT", "2-DISC", "SAVES"
};

static const char AZ_CHARS[28] = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ";

typedef struct {
    bool left_down, right_down, up_down, down_down;
    bool left_held, right_held, up_held, down_held;
    bool a, a_held, b, plus, minus, one, two, home;
    bool ir_valid;
    f32  ir_x, ir_y;
    f32  accel_roll; /* -1..+1 Wiimote tilt for 3D box spin */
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

    /* Wiimote accelerometer tilt for playful 3D box spin */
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

static void draw_studio_backdrop(void) {
    gfx_grad_rect(0, 0, SCREEN_W, 294, RGBA(10, 8, 28, 255), RGBA(28, 20, 68, 255));
    gfx_grad_rect(0, 294, SCREEN_W, 18, RGBA(76, 54, 170, 255), RGBA(20, 14, 50, 255));
    gfx_grad_rect(0, 312, SCREEN_W, SCREEN_H - 312, RGBA(14, 10, 36, 255), RGBA(4, 4, 12, 255));
}

static void draw_coverflow_3d(const GameLibrary *lib, f32 cur_scroll, u32 frame) {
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

            int bright = 255 - (int)(ad * 28.0f);
            if (bright < 115) bright = 115;
            if (bright > 255) bright = 255;

            const GameEntry *g = &lib->items[s_view_idx[vi]];
            GXTexObj *tex = covers_get_tex(g, frame);
            GXColor spine = (g->fmt == FMT_DISC) ? RGBA(90, 128, 195, 255) : RGBA(82, 66, 168, 255);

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

static void launch_game_now(const NIN_CFG *global_cfg, const AppPrefs *prefs,
                            GameLibrary *lib, int lib_idx,
                            const char *disc_override, char *err_msg, int err_sz) {
    const GameEntry *g = &lib->items[lib_idx];
    GameProfile prof;
    profiles_load(g->id, &prof);

    NIN_CFG merged;
    profiles_apply_to_nincfg(global_cfg, &prof, g, &merged);

    profiles_record_launch(lib, lib_idx);
    sound_play(SFX_LAUNCH);

    /* Instant 2-frame launch card (fast handoff straight to GameCube game!) */
    for (int f = 0; f < 2; f++) {
        gfx_begin_frame();
        draw_studio_backdrop();
        gfx_fill_rect(96, 170, 448, 138, RGBA(18, 14, 52, 245));
        gfx_outline_rect(96, 170, 448, 138, 2.0f, RGBA(185, 168, 255, 255));
        gfx_text_center(320, 194, 1.65f, RGBA(255, 224, 88, 255), "LAUNCHING GAMECUBE...");
        gfx_text_clipped(120, 236, 400, 1.35f, RGBA(255, 255, 255, 255), g->name);
        char sub[96];
        snprintf(sub, sizeof(sub), "%s%s%s",
                 (disc_override && disc_override[0]) ? "Disc 2  |  " : "",
                 g->has_profile ? "Per-Game Profile Active" : "Direct Autoboot",
                 (merged.Config & NIN_CFG_CHEATS) ? " + Cheats" : "");
        gfx_text_center(320, 272, 1.0f, RGBA(165, 220, 255, 255), sub);
        gfx_end_frame();
    }

    nincfg_launch_nintendont(&merged, g, disc_override, prefs ? prefs->exit_target : 0,
                             false, lib, err_msg, err_sz);
}

void ui_run(void) {
    GameLibrary *lib = (GameLibrary *)calloc(1, sizeof(GameLibrary));
    if (!lib) return;

    games_mount_storage(lib);

    AppPrefs prefs;
    prefs_load(&prefs);
    sound_init(prefs.sfx_enabled, prefs.ambient_bgm);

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
    FilterMode filt  = FILT_ALL;
    int sel_vidx     = 0;
    f32 cur_scroll   = 0.0f;
    u32 frame        = 0;
    int hold_frames  = 0;
    int set_row      = 0;
    int gopt_row     = 0;
    int disc_sel     = 0;

    GameProfile edit_prof;
    profiles_defaults(&edit_prof);

    /* 3D Case Inspect state */
    f32 insp_rot_y     = 0.0f;
    f32 insp_target_y  = 0.0f;
    f32 insp_rot_x     = 4.0f;
    f32 insp_disc_out  = 0.0f;
    bool insp_disc_show = true;
    f32 insp_disc_spin = 0.0f;

    char err_msg[128]  = "";
    char toast_msg[96] = "";
    int  toast_frames  = 0;

    rebuild_filter_view(lib, filt, &sel_vidx, &cur_scroll);

    /* Restore previously launched game cursor */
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

        /* ============================================================== */
        /* 1. MAIN 3D COVER FLOW SHELF                                    */
        /* ============================================================== */
        if (screen == SCR_COVERFLOW) {
            int prev_sel = sel_vidx;
            bool consumed_a = false;

            /* Wiimote IR hover & click over Filter Tabs, A-Z Bar, Side Scroll, & Action Pills */
            f32 tx = SAFE_X, ty = SAFE_Y, tw = SAFE_W;

            /* Filter pills row (top right-ish, next to title) */
            f32 fx0 = tx + 196.0f;
            f32 fw  = 54.0f;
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

            /* A-Z Quick-Jump Bar click (y = ty + 32, height 18) */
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

            /* Wiimote IR edge-glide scrolling through Cover Flow shelf! */
            if (in.ir_valid && in.ir_y > 86.0f && in.ir_y < 342.0f && s_view_cnt > 1) {
                if (in.ir_x < 108.0f && (frame % 7) == 0 && sel_vidx > 0) {
                    sel_vidx--;
                } else if (in.ir_x > SCREEN_W - 108.0f && (frame % 7) == 0 && sel_vidx < s_view_cnt - 1) {
                    sel_vidx++;
                }
            }

            /* Bottom Quick Action Pills click (PLAY | 3D FLIP | *FAV | OPTS | SETTINGS) */
            f32 by = SAFE_Y + SAFE_H - 96.0f;
            f32 pill_y = by + 44.0f;
            f32 pill_w = (tw - 20.0f - 24.0f) / 5.0f;
            if (in.ir_valid && in.a && !consumed_a && pt_in(in.ir_x, in.ir_y, tx + 10, pill_y - 2, tw - 20, 24)) {
                int p = (int)((in.ir_x - (tx + 10)) / (pill_w + 6.0f));
                if (p == 0 && s_view_cnt > 0) {
                    /* PLAY */
                    const GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
                    if (g->has_disc2) { disc_sel = 0; screen = SCR_DISC_PICK; sound_play(SFX_SELECT); }
                    else launch_game_now(&ncfg, &prefs, lib, s_view_idx[sel_vidx], NULL, err_msg, sizeof(err_msg));
                    consumed_a = true;
                } else if (p == 1 && s_view_cnt > 0) {
                    /* 3D FLIP */
                    const GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
                    covers_request_inspect(g);
                    insp_rot_y = 0.0f; insp_target_y = 180.0f; insp_rot_x = 4.0f;
                    insp_disc_out = 0.0f; insp_disc_show = true;
                    sound_play(SFX_FLIP);
                    screen = SCR_INSPECT;
                    consumed_a = true;
                } else if (p == 2 && s_view_cnt > 0) {
                    /* FAVORITE */
                    profiles_toggle_favorite(lib, s_view_idx[sel_vidx]);
                    sound_play(SFX_FAV);
                    snprintf(toast_msg, sizeof(toast_msg), "%s Favorites",
                             lib->items[s_view_idx[sel_vidx]].is_favorite ? "Added to *" : "Removed from *");
                    toast_frames = 90;
                    if (filt == FILT_FAV) rebuild_filter_view(lib, filt, &sel_vidx, &cur_scroll);
                    consumed_a = true;
                } else if (p == 3 && s_view_cnt > 0) {
                    /* PER-GAME OPTS */
                    profiles_load(lib->items[s_view_idx[sel_vidx]].id, &edit_prof);
                    gopt_row = 0;
                    sound_play(SFX_SELECT);
                    screen = SCR_GAME_OPTS;
                    consumed_a = true;
                } else if (p == 4) {
                    /* GLOBAL SETTINGS */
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

            /* D-Pad Up / Down = A-Z Letter Jump! */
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

            /* + = Jump to 3D Case Inspect / Flip!   - = Cycle Filter (ALL / FAV / RECENT / 2-DISC / SAVES) */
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
                /* [1] / [X] = Per-Game Settings & Save/Cheat Manager */
                profiles_load(lib->items[s_view_idx[sel_vidx]].id, &edit_prof);
                gopt_row = 0;
                sound_play(SFX_SELECT);
                screen = SCR_GAME_OPTS;
                continue;
            } else if (in.two) {
                /* [2] / [Y] = Toggle Favorite if pointing at star, else Batch Download Covers */
                if (!dl.running) {
                    covers_start_download_all(lib);
                    sound_play(SFX_SELECT);
                }
            } else if (in.b) {
                /* [B] = Global Nintendont Settings */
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
                    launch_game_now(&ncfg, &prefs, lib, s_view_idx[sel_vidx], NULL, err_msg, sizeof(err_msg));
                }
            }

            if (sel_vidx != prev_sel) sound_play(SFX_SLIDE);

            /* Silky 60fps spring interpolation */
            cur_scroll += ((f32)sel_vidx - cur_scroll) * 0.22f;
            if (fabsf((f32)sel_vidx - cur_scroll) < 0.005f) cur_scroll = (f32)sel_vidx;

            if (s_view_cnt > 0) covers_update_focus(lib, s_view_idx[sel_vidx]);

            /* RENDER FRAME */
            gfx_begin_frame();
            draw_studio_backdrop();
            draw_coverflow_3d(lib, cur_scroll, frame);

            /* Top Header + Filter Tabs + Counter */
            gfx_grad_rect(tx, ty, 190, 28, RGBA(94, 72, 206, 235), RGBA(52, 36, 134, 235));
            gfx_outline_rect(tx, ty, 190, 28, 2.0f, RGBA(182, 168, 255, 255));
            gfx_text_shadow(tx + 9, ty + 9, 1.2f, RGBA(255, 255, 255, 255), "NINTENDOESN'T");
            gfx_text_shadow(tx + 150, ty + 10, 1.0f, RGBA(255, 224, 92, 255), "v2");

            for (int i = 0; i < FILT_COUNT; i++) {
                f32 bx = fx0 + (f32)i * (fw + 3.0f);
                bool active = (i == (int)filt);
                bool hov = in.ir_valid && pt_in(in.ir_x, in.ir_y, bx, ty + 2, fw, 24);
                GXColor bg = active ? RGBA(84, 62, 196, 245) : (hov ? RGBA(46, 36, 112, 230) : RGBA(18, 14, 46, 210));
                GXColor bd = active ? RGBA(255, 224, 92, 255) : RGBA(110, 96, 195, 195);
                gfx_fill_rect(bx, ty + 2, fw, 24, bg);
                gfx_outline_rect(bx, ty + 2, fw, 24, active ? 2.0f : 1.0f, bd);
                gfx_text_center(bx + fw * 0.5f, ty + 10, 1.0f,
                                active ? RGBA(255, 235, 130, 255) : RGBA(205, 215, 245, 235), FILT_LABELS[i]);
            }

            char cnt_s[24];
            snprintf(cnt_s, sizeof(cnt_s), "%02d/%02d", (s_view_cnt > 0) ? (sel_vidx + 1) : 0, s_view_cnt);
            gfx_fill_rect(tx + tw - 66, ty + 2, 66, 24, RGBA(16, 12, 42, 225));
            gfx_outline_rect(tx + tw - 66, ty + 2, 66, 24, 1.0f, RGBA(135, 122, 225, 220));
            gfx_text_center(tx + tw - 33, ty + 10, 1.0f, RGBA(225, 235, 255, 255), cnt_s);

            /* A-Z Quick-Jump Bar */
            gfx_fill_rect(tx, az_y, tw, 18, RGBA(12, 10, 34, 205));
            gfx_outline_rect(tx, az_y, tw, 18, 1.0f, RGBA(82, 70, 155, 180));
            char cur_letter = (s_view_cnt > 0) ? games_first_letter(lib->items[s_view_idx[sel_vidx]].name) : '\0';
            for (int i = 0; i < 27; i++) {
                f32 lx = tx + (f32)i * az_cw;
                char chs[2] = { AZ_CHARS[i], '\0' };
                bool is_cur = (AZ_CHARS[i] == cur_letter);
                bool hov = in.ir_valid && pt_in(in.ir_x, in.ir_y, lx, az_y, az_cw, 18);
                if (is_cur || hov) {
                    gfx_fill_rect(lx, az_y + 1, az_cw, 16, is_cur ? RGBA(94, 72, 205, 240) : RGBA(54, 42, 132, 220));
                }
                gfx_text_center(lx + az_cw * 0.5f, az_y + 5, 1.0f,
                                is_cur ? RGBA(255, 232, 100, 255) : RGBA(180, 194, 235, 220), chs);
            }

            /* Cover download progress / Error / Toast banner */
            if (dl.running || dl.status_msg[0]) {
                gfx_fill_rect(tx, az_y + 22, tw, 20, RGBA(20, 32, 74, 225));
                gfx_outline_rect(tx, az_y + 22, tw, 20, 1.0f, RGBA(110, 215, 255, 220));
                gfx_text_clipped(tx + 8, az_y + 28, tw - 16, 1.0f, RGBA(145, 238, 255, 255), dl.status_msg);
            } else if (err_msg[0]) {
                gfx_fill_rect(tx, az_y + 22, tw, 22, RGBA(130, 20, 26, 235));
                gfx_outline_rect(tx, az_y + 22, tw, 22, 2.0f, RGBA(255, 110, 100, 255));
                gfx_text_clipped(tx + 8, az_y + 29, tw - 16, 1.0f, RGBA(255, 245, 220, 255), err_msg);
            } else if (toast_frames > 0) {
                gfx_fill_rect(tx + 96, az_y + 22, tw - 192, 22, RGBA(22, 54, 98, 230));
                gfx_outline_rect(tx + 96, az_y + 22, tw - 192, 22, 1.0f, RGBA(120, 235, 195, 240));
                gfx_text_center(320, az_y + 29, 1.0f, RGBA(230, 255, 240, 255), toast_msg);
            }

            /* Bottom Selected Game Plaque + Badges + Clickable Quick Pills */
            gfx_grad_rect(tx, by, tw, 72, RGBA(22, 18, 56, 232), RGBA(10, 8, 28, 242));
            gfx_outline_rect(tx, by, tw, 72, 2.0f, RGBA(155, 138, 248, 245));

            if (s_view_cnt > 0) {
                const GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
                char title[84];
                snprintf(title, sizeof(title), "%s%s", g->is_favorite ? "* " : "", g->name);
                f32 sc = (gfx_text_width(1.45f, title) <= tw - 24) ? 1.45f : 1.15f;
                f32 ttw = gfx_text_width(sc, title);
                f32 ttx = (ttw < tw - 20) ? (tx + (tw - ttw) * 0.5f) : (tx + 10.0f);
                gfx_text_clipped(ttx, by + 7, tw - 20, sc,
                                 g->is_favorite ? RGBA(255, 236, 128, 255) : RGBA(255, 255, 255, 255), title);

                /* Rich status badges: [ID6] Region Format [2 DISCS] [MEM] [GCT] [PROFILE] */
                char meta[112];
                snprintf(meta, sizeof(meta), "[%.6s] %s | %s%s%s%s%s",
                         g->id, games_region_str(g->region), games_format_str(g->fmt),
                         g->has_disc2   ? " [2 DISCS]" : "",
                         g->has_save    ? " [MEM]"     : "",
                         g->has_cheat   ? " [GCT]"     : "",
                         g->has_profile ? " [CUSTOM]"  : "");
                gfx_text_center(320, by + 27, 1.0f, RGBA(175, 212, 255, 255), meta);

                /* 5 IR-clickable quick action pills */
                const char *plbls[5] = { "[A] PLAY", "[+] 3D FLIP", g->is_favorite ? "* UNFAV" : "* FAV", "[1] GAME", "[B] GLOBAL" };
                for (int i = 0; i < 5; i++) {
                    f32 px = tx + 10.0f + (f32)i * (pill_w + 6.0f);
                    bool hov = in.ir_valid && pt_in(in.ir_x, in.ir_y, px, pill_y, pill_w, 20);
                    GXColor bg = (i == 0) ? RGBA(34, 128, 86, hov ? 255 : 225)
                                          : (hov ? RGBA(78, 60, 185, 250) : RGBA(32, 26, 76, 225));
                    GXColor bd = hov ? RGBA(255, 228, 96, 255) : RGBA(110, 96, 195, 210);
                    gfx_fill_rect(px, pill_y, pill_w, 20, bg);
                    gfx_outline_rect(px, pill_y, pill_w, 20, 1.0f, bd);
                    gfx_text_center(px + pill_w * 0.5f, pill_y + 6, 1.0f, RGBA(245, 248, 255, 255), plbls[i]);
                }
            } else {
                gfx_text_center(320, by + 26, 1.25f, RGBA(255, 205, 120, 255), "NO GAMES IN THIS FILTER (Press [-])");
            }

            /* Compact Magnavox-safe bottom hint bar */
            f32 cy = SAFE_Y + SAFE_H - 20;
            gfx_fill_rect(tx, cy, tw, 20, RGBA(8, 6, 20, 225));
            gfx_outline_rect(tx, cy, tw, 20, 1.0f, RGBA(88, 74, 165, 190));
            gfx_text_center(320, cy + 6, 1.0f, RGBA(205, 215, 245, 255),
                            "[</>]Slide [U/D]A-Z [+]3DFlip [1]Game [2]Covers [-]Filt [HOME]");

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
                /* Quick 180-degree Flip Front <-> Back! */
                insp_target_y = (fmodf(fabsf(insp_target_y), 360.0f) < 90.0f) ? 180.0f : 0.0f;
                sound_play(SFX_FLIP);
            }
            if (in.two) {
                insp_disc_show = !insp_disc_show;
                sound_play(SFX_SLIDE);
            }
            if (in.plus) {
                if (g->has_disc2) { disc_sel = 0; screen = SCR_DISC_PICK; sound_play(SFX_SELECT); }
                else launch_game_now(&ncfg, &prefs, lib, s_view_idx[sel_vidx], NULL, err_msg, sizeof(err_msg));
                continue;
            }

            /* Smooth manual spin via D-Pad, GC stick, OR Wiimote accelerometer roll! */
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
            draw_studio_backdrop();

            /* Showcase 3D Case with 360 Wrap + Sliding Mini-Disc */
            f32 shift_x = -insp_disc_out * 0.34f;
            gfx_draw_3d_case_inspect(shift_x, 0.12f, -3.55f, insp_rot_y, insp_rot_x, 1.08f,
                                     front_tex, full_tex, disc_tex, insp_disc_out, insp_disc_spin,
                                     RGBA(86, 68, 178, 255));

            f32 tx = SAFE_X, ty = SAFE_Y, tw = SAFE_W;
            gfx_fill_rect(tx, ty, tw, 26, RGBA(16, 12, 44, 225));
            gfx_outline_rect(tx, ty, tw, 26, 2.0f, RGBA(172, 156, 255, 245));
            gfx_text_shadow(tx + 10, ty + 9, 1.1f, RGBA(255, 224, 92, 255), "3D CASE INSPECT");
            gfx_text_clipped(tx + 170, ty + 9, tw - 180, 1.0f, RGBA(185, 228, 255, 255),
                             ist.status_msg[0] ? ist.status_msg : g->name);

            /* Game details card at bottom */
            f32 by = SAFE_Y + SAFE_H - 76;
            gfx_fill_rect(tx, by, tw, 52, RGBA(14, 12, 40, 232));
            gfx_outline_rect(tx, by, tw, 52, 2.0f, RGBA(145, 132, 240, 235));
            gfx_text_center(320, by + 9, 1.25f, RGBA(255, 255, 255, 255), g->name);
            char det[112];
            snprintf(det, sizeof(det), "ID:%.6s | %s | %s | Discs:%d | Save:%s | Plays:%u",
                     g->id, games_region_str(g->region), games_format_str(g->fmt),
                     g->has_disc2 ? 2 : 1,
                     g->has_save ? "YES" : "NONE",
                     (unsigned)g->play_count);
            gfx_text_center(320, by + 31, 1.0f, RGBA(180, 215, 255, 255), det);

            f32 cy = SAFE_Y + SAFE_H - 20;
            gfx_fill_rect(tx, cy, tw, 20, RGBA(8, 6, 20, 225));
            gfx_text_center(320, cy + 6, 1.0f, RGBA(210, 220, 248, 255),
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

            f32 px = 148, py = 136, pw = 344, ph = 208;
            if (in.ir_valid) {
                for (int i = 0; i < 3; i++) {
                    if (pt_in(in.ir_x, in.ir_y, px + 24, py + 76 + i * 38, pw - 48, 32)) disc_sel = i;
                }
            }

            if (in.a) {
                if (disc_sel == 0) launch_game_now(&ncfg, &prefs, lib, s_view_idx[sel_vidx], NULL, err_msg, sizeof(err_msg));
                else if (disc_sel == 1) launch_game_now(&ncfg, &prefs, lib, s_view_idx[sel_vidx], g->nin_path_disc2, err_msg, sizeof(err_msg));
                screen = SCR_COVERFLOW;
                continue;
            }

            gfx_begin_frame();
            draw_studio_backdrop();
            draw_coverflow_3d(lib, cur_scroll, frame);
            gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(4, 4, 14, 145));

            gfx_fill_rect(px, py, pw, ph, RGBA(18, 14, 52, 248));
            gfx_outline_rect(px, py, pw, ph, 2.0f, RGBA(185, 168, 255, 255));
            gfx_text_center(320, py + 16, 1.4f, RGBA(255, 224, 92, 255), "SELECT DISC");
            gfx_text_clipped(px + 18, py + 44, pw - 36, 1.0f, RGBA(215, 228, 255, 255), g->name);

            const char *dlbls[3] = { "LAUNCH DISC 1", "LAUNCH DISC 2", "CANCEL" };
            for (int i = 0; i < 3; i++) {
                f32 ry = py + 76 + (f32)i * 38;
                bool sel = (i == disc_sel);
                gfx_fill_rect(px + 24, ry, pw - 48, 32, sel ? RGBA(76, 56, 185, 255) : RGBA(28, 22, 68, 225));
                gfx_outline_rect(px + 24, ry, pw - 48, 32, sel ? 2.0f : 1.0f,
                                 sel ? RGBA(255, 224, 92, 255) : RGBA(98, 86, 175, 200));
                gfx_text_center(320, ry + 11, 1.15f, RGBA(255, 255, 255, 255), dlbls[i]);
            }
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 4. PER-GAME PROFILE, SAVE BACKUP & CHEAT MANAGER               */
        /* ============================================================== */
        if (screen == SCR_GAME_OPTS) {
            GameEntry *g = &lib->items[s_view_idx[sel_vidx]];
            const int GOPT_ROWS = 12;

            if (in.up_down)   { gopt_row = (gopt_row + GOPT_ROWS - 1) % GOPT_ROWS; sound_play(SFX_SLIDE); }
            if (in.down_down) { gopt_row = (gopt_row + 1) % GOPT_ROWS; sound_play(SFX_SLIDE); }

            f32 px = 52, py = 26, pw = 536, ph = 428;
            f32 ry0 = py + 44;
            bool ir_click = false;
            if (in.ir_valid) {
                for (int r = 0; r < GOPT_ROWS; r++) {
                    if (pt_in(in.ir_x, in.ir_y, px + 14, ry0 + (f32)r * 29.0f, pw - 28, 26)) {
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
                    case 9: edit_prof.cheats        = ((edit_prof.cheats + 1 + dir + 3) % 3) - 1; break;
                    case 10:
                        if (in.a || ir_click) {
                            profiles_backup_save(g, toast_msg, sizeof(toast_msg));
                            toast_frames = 150;
                        }
                        break;
                    case 11:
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
            draw_studio_backdrop();
            draw_coverflow_3d(lib, cur_scroll, frame);
            gfx_fill_rect(px, py, pw, ph, RGBA(12, 10, 36, 245));
            gfx_outline_rect(px, py, pw, ph, 2.0f, RGBA(175, 156, 255, 255));

            char hdr[84];
            snprintf(hdr, sizeof(hdr), "GAME PROFILE [%.6s]: %.32s", g->id, g->name);
            gfx_text_clipped(px + 16, py + 12, pw - 32, 1.25f, RGBA(255, 224, 88, 255), hdr);

            char cheat_lbl[40], save_lbl[44], ipl_lbl[40];
            snprintf(cheat_lbl, sizeof(cheat_lbl), "OCARINA CHEATS (%s)", g->has_cheat ? "GCT OK" : "NO GCT");
            snprintf(save_lbl,  sizeof(save_lbl),  "BACKUP SAVE (%s)", g->has_save ? "FOUND" : "NONE");
            snprintf(ipl_lbl,   sizeof(ipl_lbl),   "GC BIOS INTRO (%s)", lib->has_ipl_bios ? "IPL OK" : "NO IPL");

            const char *glabels[12] = {
                "STAR AS FAVORITE (*)",
                "VIDEO MODE OVERRIDE",
                "SHARP CRT (DEFLICKER OFF)",
                "VIDEO WIDTH (CRT SCALE)",
                "FORCE WIDESCREEN (16:9)",
                ipl_lbl,
                "NATIVE CONTROL (GC PORTS)",
                "MEMORY CARD EMULATION",
                "MEMCARD MULTI (SHARED)",
                cheat_lbl,
                save_lbl,
                "RESET GAME TO GLOBAL DEFAULTS"
            };

            for (int r = 0; r < GOPT_ROWS; r++) {
                f32 ry = ry0 + (f32)r * 29.0f;
                bool sel = (r == gopt_row);
                GXColor bg = (r >= 10)
                    ? (sel ? RGBA(68, 52, 165, 255) : RGBA(34, 26, 86, 225))
                    : (sel ? RGBA(56, 44, 145, 255) : RGBA(20, 16, 52, 205));
                gfx_fill_rect(px + 14, ry, pw - 28, 26, bg);
                gfx_outline_rect(px + 14, ry, pw - 28, 26, sel ? 2.0f : 1.0f,
                                 sel ? RGBA(255, 224, 88, 255) : RGBA(72, 62, 130, 165));
                gfx_text_shadow(px + 22, ry + 8, 1.05f, RGBA(242, 245, 255, 255), glabels[r]);

                const char *val = "";
                bool custom = false;
                if (r == 0)      { val = g->is_favorite ? "* YES" : "NO"; custom = g->is_favorite; }
                else if (r == 1) { val = vovr_label(edit_prof.video_mode); custom = (edit_prof.video_mode != VOVR_GLOBAL); }
                else if (r == 2) { val = tri_label(edit_prof.deflicker, "SHARP ON", "OFF"); custom = (edit_prof.deflicker != OVR_GLOBAL); }
                else if (r == 3) { val = width_label(edit_prof.video_scale); custom = (edit_prof.video_scale >= 0); }
                else if (r == 4) { val = tri_label(edit_prof.widescreen, "ON", "OFF"); custom = (edit_prof.widescreen != OVR_GLOBAL); }
                else if (r == 5) { val = tri_label(edit_prof.skip_ipl, "SKIP", "PLAY INTRO"); custom = (edit_prof.skip_ipl != OVR_GLOBAL); }
                else if (r == 6) { val = tri_label(edit_prof.native_si, "ON", "OFF"); custom = (edit_prof.native_si != OVR_GLOBAL); }
                else if (r == 7) { val = tri_label(edit_prof.memcard_emu, "ON", "OFF"); custom = (edit_prof.memcard_emu != OVR_GLOBAL); }
                else if (r == 8) { val = tri_label(edit_prof.memcard_multi, "ON", "OFF"); custom = (edit_prof.memcard_multi != OVR_GLOBAL); }
                else if (r == 9) { val = tri_label(edit_prof.cheats, "ON", "OFF"); custom = (edit_prof.cheats != OVR_GLOBAL); }
                else if (r == 10 && g->has_save) {
                    static char sb[24];
                    snprintf(sb, sizeof(sb), "%u KB -> SD", (unsigned)g->save_kb);
                    val = sb; custom = true;
                }

                if (val[0]) {
                    f32 vw = gfx_text_width(1.05f, val);
                    gfx_text_shadow(px + pw - vw - 22, ry + 8, 1.05f,
                                    custom ? RGBA(135, 245, 175, 255) : RGBA(165, 175, 215, 220), val);
                }
            }

            if (toast_frames > 0) {
                gfx_text_center(320, py + ph - 32, 1.0f, RGBA(135, 248, 195, 255), toast_msg);
            }
            gfx_text_center(320, py + ph - 16, 1.0f, RGBA(185, 198, 242, 255),
                            "[U/D] Select   [A/L/R] Change   [B/1] Save Profile & Back");
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
            continue;
        }

        /* ============================================================== */
        /* 5. GLOBAL NINTENDONT & COVERFLOW SETTINGS                      */
        /* ============================================================== */
        if (screen == SCR_SETTINGS) {
            const int NUM_ROWS = 14;
            if (in.up_down)   { set_row = (set_row + NUM_ROWS - 1) % NUM_ROWS; sound_play(SFX_SLIDE); }
            if (in.down_down) { set_row = (set_row + 1) % NUM_ROWS; sound_play(SFX_SLIDE); }

            f32 px = 52, py = 22, pw = 536, ph = 436;
            f32 ry0 = py + 38;
            bool ir_click = false;
            if (in.ir_valid) {
                for (int r = 0; r < NUM_ROWS; r++) {
                    if (pt_in(in.ir_x, in.ir_y, px + 14, ry0 + (f32)r * 26.5f, pw - 28, 24)) {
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
                    case 9:
                        prefs.sfx_enabled = !prefs.sfx_enabled;
                        prefs.ambient_bgm = prefs.sfx_enabled;
                        sound_set_options(prefs.sfx_enabled, prefs.ambient_bgm);
                        prefs_save(&prefs);
                        break;
                    case 10:
                        prefs.exit_target = (prefs.exit_target + (dir < 0 ? 2 : 1)) % 3;
                        prefs_save(&prefs);
                        break;
                    case 11:
                        if (in.a || ir_click) {
                            profiles_backup_all_saves(lib->active_dev == DEV_USB, toast_msg, sizeof(toast_msg));
                            toast_frames = 150;
                        }
                        break;
                    case 12:
                        if (in.a || ir_click) {
                            covers_start_download_all(lib);
                            nincfg_save(&ncfg, lib->active_dev == DEV_USB);
                            screen = SCR_COVERFLOW;
                            continue;
                        }
                        break;
                    case 13:
                        if (in.a || ir_click) {
                            nincfg_launch_nintendont(&ncfg, NULL, NULL, 0, true, lib, err_msg, sizeof(err_msg));
                            screen = SCR_COVERFLOW;
                            continue;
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
            draw_studio_backdrop();
            draw_coverflow_3d(lib, cur_scroll, frame);

            gfx_fill_rect(px, py, pw, ph, RGBA(12, 10, 36, 245));
            gfx_outline_rect(px, py, pw, ph, 2.0f, RGBA(165, 148, 255, 255));
            gfx_text_shadow(px + 16, py + 11, 1.3f, RGBA(255, 224, 88, 255), "NINTENDOESN'T GLOBAL SETTINGS");

            char ipl_row[48];
            snprintf(ipl_row, sizeof(ipl_row), "GAMECUBE BIOS INTRO (%s)",
                     lib->has_ipl_bios ? "ipl.bin OK" : "No ipl.bin");

            const char *labels[14] = {
                "GAME STORAGE DEVICE",
                "MEMORY CARD EMULATION",
                "MEMCARD MULTI (SHARED)",
                "MEMCARD BLOCK SIZE",
                "CRT SHARP MODE (DEFLICKER OFF)",
                "VIDEO WIDTH (CRT SCALE)",
                "FORCE WIDESCREEN (16:9)",
                ipl_row,
                "NATIVE CONTROL (GC PORTS)",
                "MENU SFX & AMBIENT PAD",
                "IN-GAME EXIT RETURN TARGET",
                "BACKUP ALL SAVES -> SD:/saves_backup",
                "DOWNLOAD MISSING COVERS (GAMETDB)",
                "OPEN CLASSIC NINTENDONT MENU"
            };

            for (int r = 0; r < NUM_ROWS; r++) {
                f32 ry = ry0 + (f32)r * 26.5f;
                bool sel = (r == set_row);
                GXColor bg = (r >= 11)
                    ? (sel ? RGBA(68, 52, 165, 255) : RGBA(34, 26, 86, 225))
                    : (sel ? RGBA(56, 44, 145, 255) : RGBA(20, 16, 52, 205));
                gfx_fill_rect(px + 14, ry, pw - 28, 24, bg);
                gfx_outline_rect(px + 14, ry, pw - 28, 24, sel ? 2.0f : 1.0f,
                                 sel ? RGBA(255, 224, 88, 255) : RGBA(72, 62, 130, 165));
                gfx_text_shadow(px + 22, ry + 7, 1.0f, RGBA(242, 245, 255, 255), labels[r]);

                if (r < 11) {
                    const char *val = "OFF";
                    bool is_on = false;
                    if (r == 0)      { val = (lib->active_dev == DEV_USB) ? "USB DRIVE" : "SD CARD"; is_on = true; }
                    else if (r == 1) { is_on = (ncfg.Config & NIN_CFG_MEMCARDEMU) != 0; val = is_on ? "ON" : "OFF"; }
                    else if (r == 2) { is_on = (ncfg.Config & NIN_CFG_MC_MULTI) != 0;   val = is_on ? "ON" : "OFF"; }
                    else if (r == 3) { is_on = true; val = mc_size_label(ncfg.MemCardBlocks); }
                    else if (r == 4) { is_on = (ncfg.VideoMode & NIN_VID_FORCE_DF) != 0; val = is_on ? "SHARP ON" : "OFF"; }
                    else if (r == 5) { is_on = (ncfg.VideoScale > 0); val = width_label(ncfg.VideoScale); }
                    else if (r == 6) { is_on = (ncfg.Config & NIN_CFG_FORCE_WIDE) != 0; val = is_on ? "ON" : "OFF"; }
                    else if (r == 7) { is_on = (ncfg.Config & NIN_CFG_SKIP_IPL) == 0;   val = is_on ? "PLAY INTRO" : "SKIP"; }
                    else if (r == 8) { is_on = (ncfg.Config & NIN_CFG_NATIVE_SI) != 0;  val = is_on ? "ON" : "OFF"; }
                    else if (r == 9) { is_on = prefs.sfx_enabled; val = is_on ? "ON" : "MUTED"; }
                    else if (r == 10){ is_on = (prefs.exit_target != EXIT_HBC); val = exit_target_label(prefs.exit_target); }

                    f32 vw = gfx_text_width(1.0f, val);
                    gfx_text_shadow(px + pw - vw - 22, ry + 7, 1.0f,
                                    is_on ? RGBA(135, 245, 175, 255) : RGBA(185, 185, 210, 255), val);
                }
            }

            if (toast_frames > 0) {
                gfx_text_center(320, py + ph - 30, 1.0f, RGBA(135, 248, 195, 255), toast_msg);
            }
            gfx_text_center(320, py + ph - 15, 1.0f, RGBA(185, 198, 242, 255),
                            "[U/D] Select   [A/L/R] Toggle   [B] Save & Return");
            if (in.ir_valid) gfx_draw_pointer(in.ir_x, in.ir_y, in.a_held);
            gfx_end_frame();
        }
    }

    sound_shutdown();
    covers_shutdown();
    games_unmount_storage(lib);
    free(lib);
}
