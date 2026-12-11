#ifndef NCF_PROFILES_H
#define NCF_PROFILES_H

#include "games.h"
#include "nincfg.h"
#include <stdbool.h>
#include <stdint.h>

/* Per-game override values: -1 = Inherit Global, 0 = Force OFF, 1 = Force ON */
typedef enum {
    OVR_GLOBAL = -1,
    OVR_OFF    = 0,
    OVR_ON     = 1
} TriOverride;

typedef enum {
    VOVR_GLOBAL      = -1,
    VOVR_AUTO        = 0,
    VOVR_FORCE_NTSC  = 1,
    VOVR_FORCE_PAL60 = 2,
    VOVR_FORCE_480P  = 3
} VideoOverride;

typedef struct {
    int video_mode;    /* VideoOverride */
    int deflicker;     /* TriOverride: ON = Force Deflicker OFF (sharp CRT!) */
    int widescreen;    /* TriOverride */
    int skip_ipl;      /* TriOverride: OFF = Play GameCube BIOS Intro! */
    int native_si;     /* TriOverride */
    int memcard_emu;   /* TriOverride */
    int memcard_multi; /* TriOverride */
    int cheats;        /* TriOverride */
    int rem_limit;     /* TriOverride */
    int video_scale;   /* -1 = Global, 0 = Auto, 40..120 = width (640..720) */
    int bba_emu;       /* TriOverride: Broadband Adapter Emulation */
    int bba_profile;   /* -1 = Global, 0..2 = Wii Network Profile 1..3 */
} GameProfile;

typedef enum {
    EXIT_HBC        = 0, /* Return to Homebrew Channel / Launching Channel */
    EXIT_PRIILOADER = 1, /* Trigger SysMenu -> Priiloader boots Nintendoesn't! */
    EXIT_NDNT_FWD   = 2  /* Patch stub to NDNT Forwarder Channel (if installed) */
} ExitTarget;

/* Global frontend preferences stored in sd:/apps/nintendoesnt/prefs.ini */
typedef struct {
    bool sfx_enabled;
    bool ambient_bgm;
    bool ir_enabled;
    bool crt_sharp_preset; /* Convenience flag indicator */
    int  exit_target;      /* ExitTarget */
    int  view_mode;        /* 0 = IPL Orbiting Ring, 1 = IPL Cover Flow */
    char nickname[16];     /* Player display name in Online Lobby */
    char relay_host[64];   /* Nintendoesn't Lobby & UDP Relay server host/IP */
    u16  lobby_port;       /* HTTP Lobby API port (default 44778) */
    u16  relay_port;       /* UDP BBA Relay port (default 44777) */
} AppPrefs;

void profiles_defaults(GameProfile *p);
bool profiles_is_default(const GameProfile *p);
bool profiles_exists(const char *id6);
bool profiles_load(const char *id6, GameProfile *p);
bool profiles_save(const char *id6, const GameProfile *p);
void profiles_delete(const char *id6);

/* Merge per-game overrides into NIN_CFG right before boot */
void profiles_apply_to_nincfg(const NIN_CFG *global_cfg, const GameProfile *prof,
                              const GameEntry *game, NIN_CFG *out_cfg);

/* App preferences */
void prefs_defaults(AppPrefs *pr);
void prefs_load(AppPrefs *pr);
void prefs_save(const AppPrefs *pr);

/* Favorites & Play History persistence (sd:/apps/nintendont_cf/library.ini) */
void profiles_apply_library_meta(GameLibrary *lib);
void profiles_toggle_favorite(GameLibrary *lib, int idx);
void profiles_record_launch(GameLibrary *lib, int idx);

/* Memory Card Save Manager (.raw backups) */
bool profiles_backup_save(const GameEntry *g, char *msg_out, int msg_sz);
int  profiles_backup_all_saves(bool from_usb, char *msg_out, int msg_sz);

/* Gecko / Ocarina Cheat helper */
bool profiles_find_gct(const GameEntry *g, char *nin_cheat_path, int path_sz);
bool profiles_has_kenobiwii(void);

const char *tri_label(int v, const char *on_str, const char *off_str);
const char *vovr_label(int v);

#endif
