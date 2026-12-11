#ifndef NCF_CHEATS_H
#define NCF_CHEATS_H

#include "games.h"
#include <gccore.h>
#include <stdbool.h>
#include <stdint.h>

#define MAX_CHEAT_ENTRIES 256
#define MAX_CHEAT_WORDS   16384 /* 64 KB word pool for up to 8,192 Gecko code lines */

typedef struct {
    char name[60];
    int  word_off;
    int  word_cnt;   /* Always even: 2 words per Gecko code line */
    bool enabled;
} CheatItem;

typedef struct {
    char      game_id[8];
    int       count;
    CheatItem items[MAX_CHEAT_ENTRIES];
    int       total_words;
    u32       words[MAX_CHEAT_WORDS];
    bool      has_txt;
    bool      has_gct;
} CheatList;

typedef struct {
    bool running;
    bool done_ok;
    char status_msg[96];
} CheatDlStatus;

/* Load & parse /txtcodes/<ID6>.txt and restore saved checkbox selections */
bool cheats_load(const GameEntry *g, CheatList *list);

/* Compile all enabled cheats into /codes/<ID6>.gct and save checkbox selections */
bool cheats_compile_gct(const GameEntry *g, const CheatList *list, char *msg_out, int msg_sz);

/* Non-blocking Wi-Fi download of https://codes.rc24.xyz/txt.php?txt=<ID6> -> sd:/txtcodes/<ID6>.txt */
void cheats_start_download(const GameEntry *g);
void cheats_get_dl_status(CheatDlStatus *out);
void cheats_shutdown(void);

#endif
