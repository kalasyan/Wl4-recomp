// Unit tests for the player's mix in the sound hardware (port/src/audio.c), run with
// wl4_headless --test-audio. They need no ROM: each case plays a square wave on PSG channel 1
// from a fresh reset and measures the output.
#include "port/audio.h"

#include <stdio.h>
#include <stdlib.h>

#define FRAMES 4096

static int sFailures;

static void Check(int ok, const char *what)
{
    if (!ok) {
        printf("audio test FAILED: %s\n", what);
        sFailures++;
    }
}

struct Capture {
    int16_t frames[FRAMES * 2];
    long long energy[2];  // sum of |sample|, left and right
};

// Plays square channel 1 at full envelope volume, routed to the sides `pan` (NR51's low nibble
// for right, high nibble for left), for the PSG group `group`, and captures FRAMES frames.
static void Play(struct Capture *c, uint8_t pan, enum PortAudioGroup group)
{
    size_t n = 0, i;

    PortAudioReset();
    PortAudioWrite(0x084, 0x80);  // SOUNDCNT_X: sound on
    PortAudioWrite(0x080, 0x77);  // NR50: full volume on both sides
    PortAudioWrite(0x081, pan);   // NR51
    PortAudioWrite(0x082, 0x02);  // SOUNDCNT_H: PSG at 100 %
    PortAudioWrite(0x062, 0x80);  // NR11: 50 % duty
    PortAudioWrite(0x063, 0xF0);  // NR12: volume 15, no envelope
    PortAudioWrite(0x064, 0x00);  // NR13
    PortAudioWrite(0x065, 0x87);  // NR14: start, frequency 0x700 (about 1 kHz)
    PortAudioSetPsgGroup(0, group);
    PortAudioRun(FRAMES * PORT_AUDIO_CYCLES_PER_SAMPLE);
    while (n < FRAMES) {
        size_t got = PortAudioTake(c->frames + n * 2, FRAMES - n);
        if (got == 0)
            break;
        n += got;
    }
    Check(n == FRAMES, "the hardware produced every frame");
    c->energy[0] = c->energy[1] = 0;
    for (i = 0; i < n; i++) {
        c->energy[0] += abs(c->frames[i * 2]);
        c->energy[1] += abs(c->frames[i * 2 + 1]);
    }
}

static int SameFrames(const struct Capture *a, const struct Capture *b)
{
    size_t i;

    for (i = 0; i < FRAMES * 2; i++)
        if (a->frames[i] != b->frames[i])
            return 0;
    return 1;
}

static void SetVolumes(unsigned int music, unsigned int effects)
{
    PortAudioSetGroupVolume(PORT_AUDIO_MUSIC, music);
    PortAudioSetGroupVolume(PORT_AUDIO_EFFECTS, effects);
}

int PortAudioTest(void)
{
    static struct Capture full, music, other;

    SetVolumes(100, 100);
    Play(&full, 0x11, PORT_AUDIO_MUSIC);
    Check(full.energy[0] > 0 && full.energy[1] > 0, "the square wave plays on both sides");
    Check(PortAudioGroupGain(PORT_AUDIO_MUSIC) == 256, "100 % is a gain of 256");

    // Music off silences a music channel, and leaves an effects channel as it was.
    SetVolumes(0, 100);
    Play(&music, 0x11, PORT_AUDIO_MUSIC);
    Check(music.energy[0] == 0 && music.energy[1] == 0, "music at 0 % silences a music channel");
    Play(&other, 0x11, PORT_AUDIO_EFFECTS);
    Check(SameFrames(&other, &full), "music at 0 % leaves an effects channel sample-identical");

    // Effects off silences an effects channel, and leaves a music channel as it was.
    SetVolumes(100, 0);
    Play(&other, 0x11, PORT_AUDIO_EFFECTS);
    Check(other.energy[0] == 0 && other.energy[1] == 0, "effects at 0 % silence an effects channel");
    Play(&music, 0x11, PORT_AUDIO_MUSIC);
    Check(SameFrames(&music, &full), "effects at 0 % leave a music channel sample-identical");

    // Half volume roughly halves the level.
    SetVolumes(50, 100);
    Play(&music, 0x11, PORT_AUDIO_MUSIC);
    Check(music.energy[0] * 10 > full.energy[0] * 4 && music.energy[0] * 10 < full.energy[0] * 6,
          "music at 50 % gives about half the level");

    // Mono: a channel panned to the right only plays on both sides, the same in every frame.
    SetVolumes(100, 100);
    Play(&other, 0x01, PORT_AUDIO_EFFECTS);
    Check(other.energy[0] == 0 && other.energy[1] > 0, "stereo keeps a right-only channel on the right");
    PortAudioSetMono(1);
    Play(&other, 0x01, PORT_AUDIO_EFFECTS);
    PortAudioSetMono(0);
    {
        size_t i, same = 0;
        for (i = 0; i < FRAMES; i++)
            same += other.frames[i * 2] == other.frames[i * 2 + 1];
        Check(same == FRAMES && other.energy[0] > 0, "mono gives left equal to right in every frame");
    }

    SetVolumes(100, 100);
    printf("audio test: %s (music channel at 100 %%: %lld; left level)\n", sFailures ? "FAILED" : "PASS",
           full.energy[0]);
    return sFailures != 0;
}
