/* Browser-side generation from the project's Chebyshev fits. */
#include <stddef.h>
#include <stdint.h>

#include "../firmware/dsp/pressure_words.inc"

static int16_t words[0x4000];

const int16_t *rom_pressure_table(void)
{
    for (uint32_t i = 0; i < 0x4000; i++)
        words[i] = pressure_word(i);
    return words;
}
