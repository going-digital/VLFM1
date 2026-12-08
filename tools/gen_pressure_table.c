#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "../firmware/dsp/pressure_words.inc"

int main(int argc, char **argv)
{
    if (argc > 2) {
        fprintf(stderr, "Usage: %s [lookup_ram.bin]\n", argv[0]);
        return 2;
    }
    FILE *image = argc == 2 ? fopen(argv[1], "rb") : NULL;
    if (argc == 2 && !image) {
        perror(argv[1]);
        return 1;
    }
    puts("/* Generated from the recovered pressure polynomial coefficients. */");
    puts("static const int16_t pressure_table[0x4000] = {");
    for (uint32_t i = 0; i < 0x4000; ++i) {
        int16_t word = pressure_word(i);
        if (image) {
            int high = fgetc(image), low = fgetc(image);
            if (high == EOF || low == EOF || (unsigned)(high * 256 + low) != (uint16_t)word) {
                fprintf(stderr, "Pressure lookup image differs at word %04x.\n", (unsigned)i);
                fclose(image);
                return 1;
            }
        }
        if ((i & 15) == 0)
            fputs("    ", stdout);
        printf("%d,%c", (int)word, (i & 15) == 15 ? '\n' : ' ');
    }
    if (image) {
        bool complete = fgetc(image) == EOF && !ferror(image);
        fclose(image);
        if (!complete) {
            fprintf(stderr, "Expected exactly 16,384 pressure lookup words.\n");
            return 1;
        }
        fprintf(stderr, "All 16,384 pressure lookup words match the recovered DSP image.\n");
    }
    puts("};");
    return ferror(stdout) ? 1 : 0;
}
