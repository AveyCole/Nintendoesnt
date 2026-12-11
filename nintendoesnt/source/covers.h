#ifndef NCF_COVERS_H
#define NCF_COVERS_H

#include "games.h"
#include <gccore.h>
#include <stdbool.h>

#define COVER_W 160
#define COVER_H 224
#define COVER_BYTES (COVER_W * COVER_H * 2)

#define FULL_COVER_W 384
#define FULL_COVER_H 256
#define FULL_COVER_BYTES (FULL_COVER_W * FULL_COVER_H * 2)

#define DISC_ART_W 160
#define DISC_ART_H 160
#define DISC_ART_BYTES (DISC_ART_W * DISC_ART_H * 2)

typedef struct {
    bool running;
    int done;
    int total;
    int downloaded;
    char current_name[64];
    char status_msg[96];
} CoverDlStatus;

typedef struct {
    bool loading;
    bool has_full_cover;
    bool has_disc_art;
    char id[8];
    char status_msg[64];
} InspectArtStatus;

void covers_init(void);
void covers_shutdown(void);
void covers_clear_cache(void);

// Tell background loader which game index is centered so +/- 6 covers stay cached at 60fps
/* view_idx maps cover-flow positions to library indices (the filtered view the
 * UI is drawing). The loader prefetches around sel_vidx in that view order. */
void covers_update_focus(const GameLibrary *lib, const int *view_idx, int view_cnt, int sel_vidx);

// Non-blocking: returns GXTexObj* for game (real box art if cached, else crisp GC case placeholder)
GXTexObj *covers_get_tex(const GameEntry *game, u32 frame_tick);

// Trigger background Wi-Fi batch download of all missing front covers from GameTDB
void covers_start_download_all(const GameLibrary *lib);
void covers_stop_download(void);
void covers_get_dl_status(CoverDlStatus *out);

// On-demand 3D Case Inspect artwork (Full wrap-around Back+Spine+Front + circular Mini-Disc!)
void covers_request_inspect(const GameEntry *game);
void covers_get_inspect_tex(const char *id6, GXTexObj **out_full, GXTexObj **out_disc,
                            InspectArtStatus *out_status);

#endif
