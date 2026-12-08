/* Verify the integer noise path against the exact C DSP using the ROM tables. */
#include <math.h>
#include <stdio.h>

#include "../firmware/dsp.c"
#include "../firmware/dsp/noise_math.inc"
#include "../firmware/synth.h"
#include "../firmware/fixed.h"

static int check_sequence(const uint8_t coefficients[4], unsigned index)
{
    static struct fmpm_dsp voice;
    float multiplier = (float)fmpm_signed16(fmpm_be16(coefficients)) / 32768.0f;
    float offset = (float)fmpm_signed16(fmpm_be16(coefficients + 2)) / 32768.0f;
    uint64_t state = 0;
    for (unsigned sample = 0; sample < 65536; ++sample) {
        double previous = double_from_bits(state);
        double feedback = fp_mul(&voice, previous, multiplier);
        double affine = fp_add(&voice, feedback, offset);
        double scaled = fp_mul(&voice, affine, 16.0);
        double centered = fp_add(&voice, fp_mul(&voice, scaled, 0.5), 0.5);
        double expected = fp_sub(&voice, scaled, floor(centered) * 2.0);
        uint64_t advanced = noise_add(noise_multiply(state, float_bits(multiplier)),
                                      noise_widen(float_bits(offset)));
        uint64_t wrapped = noise_wrap(advanced);
        float gain = (float)((sample * 2199u) & 32767u) / 32768.0f;
        uint32_t rounded = noise_narrow(noise_multiply(state, float_bits(gain)));
        if (advanced != double_bits(affine) || wrapped != double_bits(expected) ||
            rounded != float_bits((float)fp_mul(&voice, previous, gain)) || voice.failed) {
            fprintf(stderr, "Noise sequence %u diverged at sample %u.\n", index, sample);
            return -1;
        }
        state = wrapped;
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "Usage: %s synth_tables.bin\n", argv[0]);
        return 2;
    }
    static struct fmpm_synth_tables tables;
    FILE *file = fopen(argv[1], "rb");
    if (!file) {
        perror(argv[1]);
        return 1;
    }
    bool valid = fread(&tables, sizeof(tables), 1, file) == 1 && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    if (!valid) {
        fprintf(stderr, "Expected the combined synth table image from pack_factory.py.\n");
        return 1;
    }
    unsigned count = sizeof(tables.voice.noise) / sizeof(tables.voice.noise[0]);
    for (unsigned i = 0; i < count; ++i)
        if (check_sequence(tables.voice.noise[i], i) != 0)
            return 1;
    printf("All %u factory noise sequences matched for 65,536 samples each.\n", count);
    return 0;
}
