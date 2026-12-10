#include "sound.h"

#include <gccore.h>
#include <ogc/audio.h>
#include <ogc/cache.h>
#include <malloc.h>
#include <math.h>
#include <string.h>

#define SAMPLE_RATE   48000
#define DMA_SAMPLES   2048 /* 2048 stereo frames = 42.6 ms per buffer */
#define DMA_BYTES     (DMA_SAMPLES * 4)
#define NUM_DMA_BUFS  3    /* Triple-buffered ring: never overwrites active or queued DMA buffer! */
#define MAX_VOICES    6
#define LUT_SIZE      2048
#define LUT_MASK      (LUT_SIZE - 1)

typedef struct {
    volatile bool active;
    u32   phase;     /* 16.16 fixed-point index into 2048-entry sine LUT (0 .. 2048<<16) */
    u32   step;      /* starting phase increment per sample */
    u32   step_end;  /* ending phase increment per sample */
    float vol;
    float pan;       /* -1..+1 */
    int   pos;
    int   len;
    int   wave;      /* 0=pure sine, 1=warm bell (1st+2nd harmonic), 2=soft cube marimba */
} Voice;

static bool s_inited = false;
static volatile bool s_sfx_on = true;
static volatile bool s_amb_on = true;

static s16 *s_dma_buf[NUM_DMA_BUFS] = {NULL, NULL, NULL};
static volatile int s_play_idx = 0;

static float s_sin_lut[LUT_SIZE];
static Voice s_voices[MAX_VOICES];

/* Fixed-point phases for dreamy pure-sine ambient pad (zero sinf() calls in IRQ!) */
static u32 s_amb_phase[4] = {0, 0, 0, 0};
static u32 s_amb_step[4]  = {0, 0, 0, 0};
static u32 s_lfo_phase    = 0;
static u32 s_lfo_step     = 0;
static float s_lp_l = 0.0f, s_lp_r = 0.0f; /* gentle 1-pole smoothing filter */

static inline u32 freq_to_step(float hz) {
    /* Full LUT cycle = LUT_SIZE << 16 */
    double steps = ((double)hz / (double)SAMPLE_RATE) * (double)(LUT_SIZE * 65536.0);
    return (u32)steps;
}

static inline float lut_sin(u32 ph) {
    u32 i0 = (ph >> 16) & LUT_MASK;
    u32 i1 = (i0 + 1) & LUT_MASK;
    float frac = (float)(ph & 0xFFFFu) * (1.0f / 65536.0f);
    return s_sin_lut[i0] + (s_sin_lut[i1] - s_sin_lut[i0]) * frac;
}

static void spawn_voice(float f0, float f1, float vol, float ms, int wave, float pan) {
    if (!s_inited || !s_sfx_on) return;
    int slot = 0;
    for (int i = 0; i < MAX_VOICES; i++) {
        if (!s_voices[i].active) { slot = i; break; }
    }
    Voice *v = &s_voices[slot];
    v->active   = false;
    v->phase    = 0;
    v->step     = freq_to_step(f0);
    v->step_end = freq_to_step(f1);
    v->vol      = vol;
    v->pan      = pan;
    v->pos      = 0;
    v->len      = (int)((float)SAMPLE_RATE * (ms / 1000.0f));
    if (v->len < 128) v->len = 128;
    v->wave     = wave;
    v->active   = true;
}

static void mix_buffer(s16 *out) {
    for (int i = 0; i < DMA_SAMPLES; i++) {
        float l = 0.0f, r = 0.0f;

        if (s_amb_on) {
            s_lfo_phase += s_lfo_step;
            float breath = 0.60f + 0.40f * lut_sin(s_lfo_phase);

            for (int a = 0; a < 4; a++) {
                s_amb_phase[a] += s_amb_step[a];
                float s = lut_sin(s_amb_phase[a]);
                float amp = (a < 2 ? 0.018f : 0.009f) * breath;
                if (a & 1) { l += s * amp * 0.85f; r += s * amp * 1.15f; }
                else       { l += s * amp * 1.15f; r += s * amp * 0.85f; }
            }
        }

        for (int vi = 0; vi < MAX_VOICES; vi++) {
            Voice *v = &s_voices[vi];
            if (!v->active) continue;

            float t = (float)v->pos / (float)v->len;
            float env = (t < 0.06f) ? (t / 0.06f) : ((1.0f - t) * (1.0f - t));

            /* Linear pitch glide using fast integer interpolation */
            s32 dstep = (s32)v->step_end - (s32)v->step;
            u32 cur_step = (u32)((s32)v->step + (s32)((float)dstep * t));
            v->phase += cur_step;

            float s;
            if (v->wave == 0) {
                s = lut_sin(v->phase);
            } else if (v->wave == 1) {
                s = 0.78f * lut_sin(v->phase) + 0.22f * lut_sin(v->phase << 1);
            } else {
                s = 0.70f * lut_sin(v->phase) + 0.20f * lut_sin(v->phase << 1) + 0.10f * lut_sin(v->phase * 3u);
            }

            float sample = s * env * v->vol;
            l += sample * (1.0f - v->pan * 0.28f);
            r += sample * (1.0f + v->pan * 0.28f);

            v->pos++;
            if (v->pos >= v->len) v->active = false;
        }

        /* Gentle studio smoothing low-pass to eliminate any digital edge */
        s_lp_l += (l - s_lp_l) * 0.55f;
        s_lp_r += (r - s_lp_r) * 0.55f;

        float fl = s_lp_l;
        float fr = s_lp_r;
        if (fl > 0.90f) fl = 0.90f; else if (fl < -0.90f) fl = -0.90f;
        if (fr > 0.90f) fr = 0.90f; else if (fr < -0.90f) fr = -0.90f;

        out[i * 2 + 0] = (s16)(fl * 28000.0f);
        out[i * 2 + 1] = (s16)(fr * 28000.0f);
    }
    DCFlushRange(out, DMA_BYTES);
}

static void dma_callback(void) {
    if (!s_inited) return;
    /* Hardware just started previous buffer; queue pre-mixed s_play_idx,
       then mix into the completely idle 3rd buffer (next in ring)! */
    int q_idx = s_play_idx;
    int next_idx = (s_play_idx + 1) % NUM_DMA_BUFS;
    s_play_idx = next_idx;

    AUDIO_InitDMA((u32)s_dma_buf[q_idx], DMA_BYTES);
    mix_buffer(s_dma_buf[next_idx]);
}

void sound_init(bool sfx_enabled, bool ambient_enabled) {
    if (s_inited) {
        sound_set_options(sfx_enabled, ambient_enabled);
        return;
    }
    s_sfx_on = sfx_enabled;
    s_amb_on = ambient_enabled;
    memset(s_voices, 0, sizeof(s_voices));

    for (int i = 0; i < LUT_SIZE; i++) {
        s_sin_lut[i] = sinf((float)i * (6.28318530718f / (float)LUT_SIZE));
    }
    /* Dreamy GameCube-inspired pad chord (C3, G3, D4, B4) */
    s_amb_step[0] = freq_to_step(130.81f);
    s_amb_step[1] = freq_to_step(196.00f);
    s_amb_step[2] = freq_to_step(293.66f);
    s_amb_step[3] = freq_to_step(493.88f);
    s_lfo_step    = freq_to_step(0.14f);

    for (int i = 0; i < NUM_DMA_BUFS; i++) {
        s_dma_buf[i] = (s16 *)memalign(32, DMA_BYTES);
        if (!s_dma_buf[i]) return;
        memset(s_dma_buf[i], 0, DMA_BYTES);
        DCFlushRange(s_dma_buf[i], DMA_BYTES);
    }

    AUDIO_Init(NULL);
    AUDIO_SetDSPSampleRate(AI_SAMPLERATE_48KHZ);
    AUDIO_RegisterDMACallback(dma_callback);

    s_inited = true;
    s_play_idx = 1;
    mix_buffer(s_dma_buf[0]);
    mix_buffer(s_dma_buf[1]);
    AUDIO_InitDMA((u32)s_dma_buf[0], DMA_BYTES);
    AUDIO_StartDMA();
}

void sound_set_options(bool sfx_enabled, bool ambient_enabled) {
    s_sfx_on = sfx_enabled;
    s_amb_on = ambient_enabled;
}

void sound_play(SfxId id) {
    if (!s_inited || !s_sfx_on) return;
    switch (id) {
        case SFX_SLIDE:
            /* Silky warm GameCube cube-tick (pure sine + soft overtone) */
            spawn_voice(520.0f, 680.0f, 0.16f, 48.0f, 1, 0.0f);
            break;
        case SFX_SELECT:
            spawn_voice(523.25f, 523.25f, 0.18f, 115.0f, 1, -0.2f);
            spawn_voice(783.99f, 783.99f, 0.16f, 155.0f, 0,  0.2f);
            break;
        case SFX_BACK:
            spawn_voice(440.0f, 329.63f, 0.16f, 110.0f, 0, 0.0f);
            break;
        case SFX_FLIP:
            spawn_voice(392.00f, 659.25f, 0.16f, 175.0f, 1, -0.3f);
            spawn_voice(783.99f, 987.77f, 0.12f, 220.0f, 0,  0.3f);
            break;
        case SFX_FAV:
            spawn_voice(659.25f, 880.00f, 0.16f, 130.0f, 1, -0.2f);
            spawn_voice(987.77f, 1318.5f, 0.14f, 190.0f, 0,  0.2f);
            break;
        case SFX_LAUNCH:
            spawn_voice(261.63f, 261.63f, 0.18f, 420.0f, 1, -0.3f);
            spawn_voice(392.00f, 392.00f, 0.15f, 440.0f, 1,  0.0f);
            spawn_voice(523.25f, 523.25f, 0.15f, 460.0f, 0,  0.3f);
            spawn_voice(659.25f, 783.99f, 0.14f, 480.0f, 0,  0.15f);
            break;
    }
}

void sound_shutdown(void) {
    if (!s_inited) return;
    s_inited = false;
    AUDIO_StopDMA();
    AUDIO_RegisterDMACallback(NULL);
    for (int i = 0; i < NUM_DMA_BUFS; i++) {
        if (s_dma_buf[i]) { free(s_dma_buf[i]); s_dma_buf[i] = NULL; }
    }
}
