#ifndef NCF_SOUND_H
#define NCF_SOUND_H

#include <stdbool.h>

typedef enum {
    SFX_SLIDE = 0,
    SFX_SELECT,
    SFX_BACK,
    SFX_FLIP,
    SFX_FAV,
    SFX_LAUNCH
} SfxId;

void sound_init(bool sfx_enabled, bool ambient_enabled);
void sound_set_options(bool sfx_enabled, bool ambient_enabled);
void sound_play(SfxId id);
void sound_shutdown(void);

#endif
