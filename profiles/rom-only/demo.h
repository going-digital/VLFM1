#ifndef FMPM_ROM_DEMO_H
#define FMPM_ROM_DEMO_H

#include <stdint.h>

enum { ROM_DEMO_COUNT = 10 };

/* Serialized by docs/rom-demos.js. Offsets are relative to factory_bank. */
struct fmpm_demo_song {
    char name[10];
    uint16_t events;
    uint32_t score, voice;
};
_Static_assert(sizeof(struct fmpm_demo_song) == 20, "ROM demo directory layout");

#endif
