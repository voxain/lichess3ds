/* Short UI/game sounds, synthesized at startup (no audio assets) and played through NDSP. */
#include "sound.h"

#include <3ds.h>
#include <math.h>
#include <string.h>

#define RATE     22050
#define CHANNELS 4
#define TAU      6.28318530718f

static int g_ok, g_enabled = 1, g_volume = 7, g_next;
static s16 *g_pcm[SND_COUNT];
static u32 g_len[SND_COUNT];
static ndspWaveBuf g_wave[CHANNELS];

/* ---------- tiny synth ---------- */

static u32 g_seed = 0x1234567;
static float noise(void)
{
    g_seed = g_seed * 1664525u + 1013904223u;
    return ((g_seed >> 9) & 0x7FFF) / 16384.0f - 1.0f;
}

typedef struct { float *buf; int n; } Mix;

/* Damped sine with optional pitch drop: the body of a wooden "tock". */
static void add_tone(Mix *m, float t0, float freq, float freq_end, float dur, float decay, float amp)
{
    int s0 = (int)(t0 * RATE), n = (int)(dur * RATE);
    float phase = 0;
    for (int i = 0; i < n && s0 + i < m->n; i++) {
        float t = (float)i / RATE;
        float f = freq + (freq_end - freq) * (t / dur);
        phase += TAU * f / RATE;
        float env = fminf(1.0f, t / 0.002f) * expf(-t * decay);
        m->buf[s0 + i] += amp * env * sinf(phase);
    }
}

/* Band-limited noise burst: the "click" of a piece touching the board. */
static void add_click(Mix *m, float t0, float dur, float decay, float amp, float brightness)
{
    int s0 = (int)(t0 * RATE), n = (int)(dur * RATE);
    float lp = 0, hp_prev = 0, hp = 0;
    for (int i = 0; i < n && s0 + i < m->n; i++) {
        float t = (float)i / RATE;
        float x = noise();
        lp += brightness * (x - lp);          /* low-pass */
        hp = 0.92f * (hp + lp - hp_prev);     /* high-pass removes rumble */
        hp_prev = lp;
        m->buf[s0 + i] += amp * expf(-t * decay) * hp;
    }
}

/* Bell-like note with a soft second partial. */
static void add_bell(Mix *m, float t0, float freq, float dur, float amp)
{
    int s0 = (int)(t0 * RATE), n = (int)(dur * RATE);
    for (int i = 0; i < n && s0 + i < m->n; i++) {
        float t = (float)i / RATE;
        float env = fminf(1.0f, t / 0.004f) * expf(-t * 7.0f);
        m->buf[s0 + i] += amp * env * (sinf(TAU * freq * t) + 0.35f * sinf(TAU * freq * 2.01f * t)
                                       + 0.12f * sinf(TAU * freq * 3.02f * t));
    }
}

static int render(SoundId id, float *buf, int max)
{
    Mix m = { buf, max };
    memset(buf, 0, sizeof(float) * (size_t)max);
    float len = 0.1f;
    switch (id) {
    case SND_MOVE:
        add_tone(&m, 0, 210, 150, 0.08f, 55, 0.55f);
        add_click(&m, 0, 0.03f, 160, 0.9f, 0.35f);
        len = 0.09f;
        break;
    case SND_CAPTURE:
        add_tone(&m, 0, 240, 140, 0.11f, 40, 0.6f);
        add_click(&m, 0, 0.04f, 110, 1.0f, 0.5f);
        add_tone(&m, 0.035f, 190, 120, 0.09f, 50, 0.45f);
        add_click(&m, 0.035f, 0.03f, 140, 0.7f, 0.4f);
        len = 0.13f;
        break;
    case SND_CHECK:
        add_bell(&m, 0, 880, 0.18f, 0.28f);
        add_bell(&m, 0.07f, 1174.7f, 0.25f, 0.28f);
        len = 0.32f;
        break;
    case SND_START:
        add_bell(&m, 0, 523.3f, 0.5f, 0.25f);
        add_bell(&m, 0.09f, 659.3f, 0.5f, 0.25f);
        add_bell(&m, 0.18f, 784.0f, 0.6f, 0.25f);
        len = 0.8f;
        break;
    case SND_END:
        add_bell(&m, 0, 784.0f, 0.5f, 0.25f);
        add_bell(&m, 0.11f, 659.3f, 0.5f, 0.25f);
        add_bell(&m, 0.22f, 523.3f, 0.8f, 0.28f);
        len = 1.0f;
        break;
    case SND_LOWTIME:
        add_tone(&m, 0, 1500, 1500, 0.035f, 90, 0.35f);
        add_tone(&m, 0.12f, 1500, 1500, 0.035f, 90, 0.35f);
        len = 0.17f;
        break;
    case SND_NOTIFY:
        add_bell(&m, 0, 1318.5f, 0.6f, 0.3f);
        len = 0.6f;
        break;
    case SND_ERROR:
        add_tone(&m, 0, 160, 120, 0.12f, 25, 0.4f);
        len = 0.13f;
        break;
    case SND_CLICK:
        add_click(&m, 0, 0.015f, 300, 0.45f, 0.6f);
        len = 0.02f;
        break;
    default: break;
    }
    int n = (int)(len * RATE);
    return n < max ? n : max;
}

/* ---------- public API ---------- */

int sound_init(void)
{
    if (R_FAILED(ndspInit())) return 0;
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    for (int ch = 0; ch < CHANNELS; ch++) {
        ndspChnReset(ch);
        ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
        ndspChnSetRate(ch, RATE);
        ndspChnSetFormat(ch, NDSP_FORMAT_MONO_PCM16);
    }
    static float scratch[RATE]; /* 1 s of render space */
    for (int i = 0; i < SND_COUNT; i++) {
        int n = render((SoundId)i, scratch, RATE);
        g_pcm[i] = linearAlloc((size_t)n * sizeof(s16));
        if (!g_pcm[i]) continue;
        for (int k = 0; k < n; k++) {
            float v = scratch[k];
            if (v > 1) v = 1;
            if (v < -1) v = -1;
            g_pcm[i][k] = (s16)(v * 30000);
        }
        g_len[i] = (u32)n;
        DSP_FlushDataCache(g_pcm[i], (u32)n * sizeof(s16));
    }
    g_ok = 1;
    sound_set(g_enabled, g_volume);
    return 1;
}

void sound_exit(void)
{
    if (!g_ok) return;
    for (int ch = 0; ch < CHANNELS; ch++) ndspChnWaveBufClear(ch);
    ndspExit();
    for (int i = 0; i < SND_COUNT; i++) if (g_pcm[i]) linearFree(g_pcm[i]);
    g_ok = 0;
}

int sound_available(void) { return g_ok; }

void sound_set(int enabled, int volume)
{
    g_enabled = enabled;
    g_volume = volume < 1 ? 1 : volume > 10 ? 10 : volume;
    if (!g_ok) return;
    float v = (g_volume / 10.0f);
    v = v * v; /* perceptual curve */
    float mix[12] = {0};
    mix[0] = mix[1] = v;
    for (int ch = 0; ch < CHANNELS; ch++) ndspChnSetMix(ch, mix);
}

void sound_play(SoundId id)
{
    if (!g_ok || !g_enabled || id < 0 || id >= SND_COUNT || !g_pcm[id]) return;
    int ch = g_next++ % CHANNELS;
    ndspChnWaveBufClear(ch);
    memset(&g_wave[ch], 0, sizeof g_wave[ch]);
    g_wave[ch].data_pcm16 = g_pcm[id];
    g_wave[ch].nsamples = g_len[id];
    ndspChnWaveBufAdd(ch, &g_wave[ch]);
}
