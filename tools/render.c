/* Desktop smoke renderer for the C synth. It uses the same asset files as firmware. */
#include "custom_voice.h"
#include "synth.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { STEPS = 20, SLICE_FRAMES = FMPM_SAMPLE_RATE / 10, PCM_BYTES = SLICE_FRAMES * STEPS * 2 };

static int read_exact(const char *path, void *data, size_t bytes)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return -1;
    int result = fread(data, 1, bytes, file) == bytes && fgetc(file) == EOF && !ferror(file) ? 0 : -1;
    fclose(file);
    return result;
}

static int read_custom_sysex(const char *path, uint8_t record[FMPM_PATCH_BYTES])
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return -1;
    struct fmpm_custom_bulk_reader reader = {0};
    struct fmpm_custom_voice voice = {0};
    bool complete = false, rejected = false;
    for (int byte; (byte = fgetc(file)) != EOF;) {
        struct fmpm_custom_block block;
        int result = fmpm_custom_bulk_feed(&reader, (uint8_t)byte, &block);
        if (result == 1) {
            result = fmpm_custom_voice_add(&voice, &block);
            complete = result == 1;
        }
        if (result < 0) {
            rejected = true;
            break;
        }
    }
    bool valid = complete && !rejected && !reader.receiving && !ferror(file);
    fclose(file);
    if (!valid)
        return -1;
    memcpy(record, voice.record, FMPM_PATCH_BYTES);
    return 0;
}

static uint8_t *read_bank(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return NULL;
    uint8_t *bytes = NULL;
    if (fseek(file, 0, SEEK_END) == 0) {
        long length = ftell(file);
        if (length > 0 && length <= FMPM_PATCH_COUNT * (FMPM_PATCH_BYTES + 16) &&
            fseek(file, 0, SEEK_SET) == 0) {
            *size = (size_t)length;
            bytes = malloc(*size);
            if (bytes && fread(bytes, 1, *size, file) != *size) {
                free(bytes);
                bytes = NULL;
            }
        }
    }
    fclose(file);
    return bytes;
}

static void little_endian(FILE *file, uint32_t value, unsigned bytes)
{
    for (unsigned i = 0; i < bytes; ++i)
        fputc((int)((value >> (8 * i)) & 255), file);
}

static void wav_header(FILE *file)
{
    fwrite("RIFF", 1, 4, file);
    little_endian(file, 36 + PCM_BYTES, 4);
    fwrite("WAVEfmt ", 1, 8, file);
    little_endian(file, 16, 4);
    little_endian(file, 1, 2);
    little_endian(file, 1, 2);
    little_endian(file, FMPM_SAMPLE_RATE, 4);
    little_endian(file, FMPM_SAMPLE_RATE * 2, 4);
    little_endian(file, 2, 2);
    little_endian(file, 16, 2);
    fwrite("data", 1, 4, file);
    little_endian(file, PCM_BYTES, 4);
}

static int render_phrase(struct fmpm_synth *synth, FILE *file, uint8_t *scratch, float minimum_peak)
{
    static const struct { unsigned step; uint8_t status, first, second; } events[] = {
        {1, 0xb0, 2, 25}, {1, 0x90, 60, 96}, {3, 0xb0, 2, 60}, {5, 0x90, 67, 96},
        {7, 0xb0, 2, 105}, {9, 0xe0, 0, 72}, {11, 0x80, 67, 0}, {11, 0xe0, 0, 64},
        {13, 0x80, 60, 0}, {13, 0xb0, 2, 0},
    };
    unsigned next_event = 0;
    float peak = 0.0f;
    wav_header(file);
    for (unsigned step = 0; step < STEPS; ++step) {
        while (next_event < sizeof(events) / sizeof(events[0]) && events[next_event].step == step) {
            if (fmpm_synth_message(synth, events[next_event].status, events[next_event].first,
                                    events[next_event].second, scratch) != 0)
                return -1;
            ++next_event;
        }
        for (unsigned remaining = SLICE_FRAMES; remaining != 0;) {
            float frames[128];
            unsigned count = remaining < 128 ? remaining : 128;
            if (fmpm_synth_render(synth, frames, count) != 0)
                return -1;
            for (unsigned i = 0; i < count; ++i) {
                peak = fmaxf(peak, fabsf(frames[i]));
                float sample = fmaxf(-1.0f, fminf(1.0f, frames[i]));
                little_endian(file, (uint16_t)(int16_t)(sample * 32767.0f), 2);
            }
            remaining -= count;
        }
    }
    fprintf(stderr, "%.8s dry peak %.3f\n", (const char *)synth->performance.preset.header, (double)peak);
    return peak < minimum_peak || ferror(file) ? -1 : 0;
}

static int check_bank(struct fmpm_synth *synth, uint8_t *scratch, FILE *capture)
{
    const uint8_t gesture[] = {
        0xb0, 2, 42, 0x90, 72, 96,
        0xb0, 2, 104, 0xe0, 0, 70, 0x90, 86, 102,
        0x80, 86, 0, 72, 0, 0xb0, 2, 0,
    };
    const unsigned stops[] = {6, 15, sizeof(gesture)};
    unsigned blocks = capture ? 32 : 8;
    float frames[256];
    for (unsigned bank = 0; bank < 2; ++bank) {
        if (fmpm_synth_message(synth, 0xb0, 32, (uint8_t)bank, scratch) != 0)
            return -1;
        for (unsigned program = 0; program < 128; ++program) {
            struct fmpm_midi_parser parser = {0};
            int result = fmpm_synth_message(synth, 0xb0, 120, 0, scratch);
            if (result == 0)
                result = fmpm_synth_message(synth, 0xc0, (uint8_t)program, 0, scratch);
            if (result == 0)
                result = fmpm_synth_message(synth, 0xe0, 0, 64, scratch);
            bool sounded = false;
            unsigned next = 0;
            for (unsigned step = 0; step < sizeof(stops) / sizeof(stops[0]) && result == 0; ++step) {
                while (next < stops[step] && result == 0)
                    result = fmpm_synth_byte(synth, &parser, gesture[next++], scratch);
                for (unsigned block = 0; block < blocks && result == 0; ++block) {
                    result = fmpm_synth_render(synth, frames, sizeof(frames) / sizeof(frames[0]));
                    for (unsigned i = 0; i < sizeof(frames) / sizeof(frames[0]) && result == 0; ++i) {
                        if (!isfinite(frames[i]))
                            result = -1;
                        sounded |= fabsf(frames[i]) >= 1.0f / 32768.0f;
                        if (capture) {
                            uint32_t word;
                            memcpy(&word, &frames[i], sizeof(word));
                            little_endian(capture, word, 4);
                        }
                    }
                }
            }
            if (result != 0 || synth->performance.bank != bank || synth->performance.program != program) {
                fprintf(stderr, "C synth failed on bank %u, program %u, gesture byte %u.\n",
                        bank + 1, program + 1, next);
                return -1;
            }
            if (!sounded) {
                fprintf(stderr, "Silent C render on bank %u, program %u.\n", bank + 1, program + 1);
                return -1;
            }
        }
    }
    fprintf(stderr, "All 256 factory programs produced finite output above one PCM step.\n");
    return 0;
}

static int check_key(struct fmpm_synth *synth, uint8_t *scratch, uint8_t key)
{
    const uint8_t velocities[] = {1, 96, 127};
    const uint8_t controls[][3] = {{127, 0, 64}, {35, 0, 0}, {105, 127, 127}};
    float frames[224];
    for (unsigned step = 0; step < sizeof(controls) / sizeof(controls[0]); ++step) {
        if (fmpm_synth_message(synth, 0xb0, 2, controls[step][0], scratch) != 0 ||
            fmpm_synth_message(synth, 0xe0, controls[step][1], controls[step][2], scratch) != 0)
            return -1;
        if (step == 0 &&
            (fmpm_synth_message(synth, 0x90, key, velocities[key % 3], scratch) != 0 ||
             synth->performance.active_note != key))
            return -1;
        if (fmpm_synth_render(synth, frames, sizeof(frames) / sizeof(frames[0])) != 0)
            return -1;
        for (unsigned i = 0; i < sizeof(frames) / sizeof(frames[0]); ++i)
            if (!isfinite(frames[i]))
                return -1;
    }
    uint8_t release = key % 2 == 0 ? 0x80 : 0x90;
    if (fmpm_synth_message(synth, release, key, 0, scratch) != 0 ||
        synth->performance.active_note != 128)
        return -1;
    return 0;
}

static int check_key_range(struct fmpm_synth *synth, uint8_t *scratch)
{
    if (fmpm_synth_message(synth, 0xb0, 0, 33, scratch) != 0)
        return -1;
    for (unsigned bank = 0; bank < 2; ++bank) {
        if (fmpm_synth_message(synth, 0xb0, 32, (uint8_t)bank, scratch) != 0)
            return -1;
        for (unsigned program = 0; program < 128; ++program) {
            if (fmpm_synth_message(synth, 0xc0, (uint8_t)program, 0, scratch) != 0 ||
                synth->performance.bank != bank || synth->performance.program != program) {
                fprintf(stderr, "Could not select bank %u, program %u.\n", bank + 1, program + 1);
                return -1;
            }
            for (unsigned key = 0; key < 128; ++key) {
                if (check_key(synth, scratch, (uint8_t)key) != 0) {
                    fprintf(stderr, "C synth failed on bank %u, program %u (%.8s), MIDI key %u.\n",
                            bank + 1, program + 1, (const char *)synth->performance.preset.header, key);
                    return -1;
                }
            }
        }
    }
    fprintf(stderr, "All 32,768 factory program and MIDI key combinations passed.\n");
    return 0;
}

static bool display_number(const char *text, unsigned limit, unsigned *index)
{
    char *end;
    unsigned long value = strtoul(text, &end, 10);
    if (end == text || *end != '\0' || value == 0 || value > limit)
        return false;
    *index = (unsigned)value - 1;
    return true;
}

int main(int argc, char **argv)
{
    if (argc < 6 || argc > 8) {
        fprintf(stderr, "Usage: %s factory.bin synth_tables.bin synthesis_data.bin post_data.bin "
                        "output.wav [bank program | --voice record.bin | --sysex voice.syx] | "
                        "--check-bank [capture.f32] | --check-key-range\n", argv[0]);
        return 2;
    }
    bool check_all = strcmp(argv[5], "--check-bank") == 0;
    bool check_keys = strcmp(argv[5], "--check-key-range") == 0;
    bool sysex = argc == 8 && strcmp(argv[6], "--sysex") == 0;
    bool custom_voice = sysex || (argc == 8 && strcmp(argv[6], "--voice") == 0);
    unsigned voice_bank = 0, program = 0;
    if ((check_keys && argc != 6) || (check_all && argc == 8) || (!check_all && argc == 7) ||
        (argc == 8 && !custom_voice && (!display_number(argv[6], 2, &voice_bank) || !display_number(argv[7], 128, &program)))) {
        fprintf(stderr, "Expected a bank and program, --voice record.bin, --sysex voice.syx, or an optional path for --check-bank.\n");
        return 2;
    }
    static struct fmpm_synth_tables tables;
    static struct fmpm_synth synth;
    static uint8_t initial[FMPM_DSP_INIT_BYTES], post[FMPM_DSP_POST_BYTES], scratch[FMPM_PATCH_GROUP_BYTES];
    size_t bank_size = 0;
    uint8_t *bank = read_bank(argv[1], &bank_size);
    if (!bank || read_exact(argv[2], &tables, sizeof(tables)) != 0 ||
        read_exact(argv[3], initial, sizeof(initial)) != 0 || read_exact(argv[4], post, sizeof(post)) != 0) {
        fprintf(stderr, "Could not read synth assets.\n");
        free(bank);
        return 1;
    }
    const struct fmpm_synth_assets assets = fmpm_synth_assets(&tables, initial, post, bank, bank_size);
    if (fmpm_synth_init(&synth, &assets, scratch) != 0) {
        fprintf(stderr, "Could not initialise C synth.\n");
        free(bank);
        return 1;
    }
    if (check_keys) {
        int result = check_key_range(&synth, scratch);
        free(bank);
        return result != 0;
    }
    if (check_all) {
        FILE *capture = argc == 7 ? fopen(argv[6], "wb") : NULL;
        if (argc == 7 && !capture) {
            perror(argv[6]);
            free(bank);
            return 1;
        }
        int result = check_bank(&synth, scratch, capture);
        if (capture && fclose(capture) != 0) {
            perror(argv[6]);
            result = -1;
        }
        free(bank);
        return result != 0;
    }
    if (custom_voice) {
        uint8_t record[FMPM_PATCH_BYTES];
        int result = sysex ? read_custom_sysex(argv[7], record) : read_exact(argv[7], record, sizeof(record));
        if (result != 0 || fmpm_synth_replace_voice(&synth, record) != 0) {
            fprintf(stderr, "Could not load one complete Custom voice from %s.\n", argv[7]);
            free(bank);
            return 1;
        }
    } else if (argc == 8 && fmpm_synth_select(&synth, voice_bank, program, scratch) != 0) {
        fprintf(stderr, "Could not select bank %u, program %u.\n", voice_bank + 1, program + 1);
        free(bank);
        return 1;
    }
    FILE *file = fopen(argv[5], "wb");
    if (!file) {
        perror(argv[5]);
        free(bank);
        return 1;
    }
    int result = render_phrase(&synth, file, scratch, argc == 8 ? 1.0f / 32768.0f : 0.001f);
    int close_result = fclose(file);
    free(bank);
    if (result != 0 || close_result != 0) {
        fprintf(stderr, "C render failed at frame %u.\n", (unsigned)(0u - synth.cursor));
        return 1;
    }
    return 0;
}
