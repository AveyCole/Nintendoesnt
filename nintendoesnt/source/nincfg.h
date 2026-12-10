#ifndef NCF_NINCFG_H
#define NCF_NINCFG_H

#include "games.h"
#include <gccore.h>
#include <stdbool.h>
#include <stdint.h>

// Exact official fix94/nintendont NIN_CFG v0x0000000B binary layout!
#define NIN_CFG_MAGIC   0x01070CF6u
#define NIN_CFG_VERSION 0x0000000Bu
#define NIN_CFG_MAXPAD  4u

typedef struct {
    unsigned int  Magicbytes;
    unsigned int  Version;
    unsigned int  Config;
    unsigned int  VideoMode;
    unsigned int  Language;
    char          GamePath[255];
    char          CheatPath[255];
    unsigned int  MaxPads;
    unsigned int  GameID;
    unsigned char MemCardBlocks;
    signed char   VideoScale;
    signed char   VideoOffset;
    unsigned char NetworkProfile;
    unsigned int  WiiUGamepadSlot;
} NIN_CFG;

enum {
    NIN_CFG_CHEATS     = (1u << 0),
    NIN_CFG_MEMCARDEMU = (1u << 3),
    NIN_CFG_CHEAT_PATH = (1u << 4),
    NIN_CFG_FORCE_WIDE = (1u << 5),
    NIN_CFG_FORCE_PROG = (1u << 6),
    NIN_CFG_AUTO_BOOT  = (1u << 7),
    NIN_CFG_REMLIMIT   = (1u << 8),
    NIN_CFG_USB        = (1u << 10),
    NIN_CFG_LED        = (1u << 11),
    NIN_CFG_MC_MULTI   = (1u << 13),
    NIN_CFG_NATIVE_SI  = (1u << 14),
    NIN_CFG_CC_RUMBLE  = (1u << 17),
    NIN_CFG_SKIP_IPL   = (1u << 18),
    NIN_CFG_BBA_EMU    = (1u << 19),
};

enum {
    NIN_VID_AUTO       = (0u << 16),
    NIN_VID_FORCE      = (1u << 16),
    NIN_VID_NONE       = (2u << 16),
    NIN_VID_FORCE_DF   = (4u << 16), /* Exact official fix94/nintendont Force Deflicker OFF! */
    NIN_VID_FORCE_NTSC = (1u << 2),
    NIN_VID_FORCE_PAL60= (1u << 1),
    NIN_VID_PROG       = (1u << 4),
};

#define NIN_LAN_AUTO ((unsigned int)-1)

void nincfg_init_defaults(NIN_CFG *cfg);
bool nincfg_load(NIN_CFG *cfg, bool from_usb);
bool nincfg_save(const NIN_CFG *cfg, bool to_usb);

// Launch official Nintendont DOL via MEM2 trampoline with argv NIN_CFG autoboot!
// Optional disc_path_override lets 2-disc games launch Disc 2 directly.
// Returns false only if nintendont.dol / boot.dol could not be found on SD/USB.
bool nincfg_launch_nintendont(const NIN_CFG *launch_cfg_in, const GameEntry *game,
                              const char *disc_path_override, int exit_target,
                              bool classic_menu_only, GameLibrary *lib,
                              char *err_out, int err_sz);

#endif
