#ifndef NCF_GAMES_H
#define NCF_GAMES_H

#include <gccore.h>
#include <stdbool.h>
#include <stdint.h>

#define MAX_GAMES 512

typedef enum {
    DEV_SD = 0,
    DEV_USB = 1
} StorageDev;

typedef enum {
    FMT_FULL = 0,
    FMT_SHRUNK,
    FMT_CISO,
    FMT_FST,
    FMT_DISC
} DiscFormat;

typedef struct {
    char id[8];              // 6-char GameCube ID (e.g. GALE01) + NUL
    char name[72];           // Clean display title
    char nin_path[256];      // Disc 1 Nintendont GamePath (or "di")
    char nin_path_disc2[256];// Optional Disc 2 Nintendont GamePath (grouped!)
    bool has_disc2;          // True when 2-disc game is collapsed into one cover
    u8   disc_num;           // 0 = Disc 1, 1 = Disc 2 (only if ungrouped)
    u8   region;             // 0=JPN, 1=USA, 2=PAL, 4=KOR
    DiscFormat fmt;
    bool is_usb;

    // Enriched library metadata (badges, filters & sorting)
    bool has_save;           // True if /saves/<ID4>.raw exists
    u32  save_kb;            // Size of .raw save file in KB
    bool has_cheat;          // True if /codes/<ID6>.gct exists
    bool has_profile;        // True if per-game override profile exists
    bool is_favorite;        // User-starred favorite
    u8   bba_mode;           // 0=None, 1=BBA LAN (MKDD/Kirby/1080), 2=BBA Online (PSO/Homeland)
    u32  play_count;         // Number of launches from CoverFlow
    u32  last_played_seq;    // Monotonic sequence for "Recently Played" sort
} GameEntry;

typedef struct {
    bool sd_mounted;
    bool usb_mounted;
    bool has_ipl_bios;       // True if GameCube BIOS (ipl.bin / iplusa.bin / etc.) exists
    char ipl_path[64];
    StorageDev active_dev;
    int count;
    GameEntry items[MAX_GAMES];
} GameLibrary;

void games_mount_storage(GameLibrary *lib);
void games_unmount_storage(GameLibrary *lib);
int  games_scan(GameLibrary *lib, StorageDev dev);
void games_refresh_badges(GameLibrary *lib);

const char *games_region_str(u8 region);
const char *games_format_str(DiscFormat fmt);
const char *games_gametdb_region(const char *id6);
char        games_first_letter(const char *name);

#endif
