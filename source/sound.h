#ifndef SOUND_H
#define SOUND_H

typedef enum {
    SND_MOVE, SND_CAPTURE, SND_CHECK, SND_START, SND_END, SND_LOWTIME, SND_NOTIFY, SND_ERROR, SND_CLICK,
    SND_COUNT
} SoundId;

/* Needs SD:/3ds/dspfirm.cdc (made by the DSP1 homebrew). Returns 0 when audio is unavailable. */
int  sound_init(void);
void sound_exit(void);
int  sound_available(void);
void sound_set(int enabled, int volume /* 1..10 */);
void sound_play(SoundId id);

#endif
