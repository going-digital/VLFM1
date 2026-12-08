#!/usr/bin/env python3
"""Check the FM-1 Bluetooth MIDI decoder and the two receive queues."""

import argparse
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from build_fm1 import stage_platform


CHECK = r"""
static void decode_event(void *context, uint32_t packet, uint16_t time)
{
    (void)context;
    ble_app_midi_in(packet, time, time);
}

static void fill_audio_queue(uint32_t packet)
{
    for (unsigned i = 0; i < BQ; ++i) {
#if FM1B_BLE_MIDI_TIME
        ble_midi_receive_at(packet, 0);
#else
        ble_midi_receive(packet, 0);
#endif
    }
}

static void check_overflow(void)
{
    const uint32_t old_note = 0x643c9009, other_note = 0x64439009, fresh_note = 0x64459009;
    uint32_t packet, from;
    own_role = 1;
    ble_app_midi_in(old_note, 0, 0);
    own_role = 2;
    ble_app_midi_in(other_note, 0, 0);
    own_midi_drain();

    oi_w = oi_r = UINT32_MAX - IQ / 2;
    for (unsigned i = 0; i < IQ; ++i) {
        own_role = (uint8_t)(1 + i % 2);
        ble_app_midi_in(own_role == 1 ? old_note : other_note, 0, 0);
    }
    own_role = 1;
    ble_app_midi_in(0x0000f80f, 0, 0);
    ble_app_midi_in(0x25242304, 0, 0);  /* SysEx continuation. */
    assert(!own_loss_pending[0]);
    ble_app_midi_in(0x003c8008, 0, 0);
    own_midi_drain();
    assert(plat_ble_midi_lost() == TO_BLE_HOST && plat_ble_midi_lost() == 0u);
    assert(oi_w == oi_r);

    ble_app_midi_in(fresh_note, 0, 0);
    own_midi_drain();
    for (unsigned i = 0; i < 1 + IQ / 2; ++i)
        assert(ble_midi_in(&packet, &from) && packet == other_note && from == TO_BLE_DEV);
    assert(ble_midi_in(&packet, &from) && packet == fresh_note && from == TO_BLE_HOST);
    assert(!ble_midi_in(&packet, &from));

    own_role = 2;
    for (unsigned i = 0; i < IQ; ++i)
        ble_app_midi_in(other_note, 0, 0);
    ble_app_midi_in(0x00438008, 0, 0);
    own_midi_drain();
    assert(plat_ble_midi_lost() == TO_BLE_DEV && plat_ble_midi_lost() == 0u);
    assert(oi_w == oi_r && !ble_midi_in(&packet, &from));
}

int main(void)
{
    const uint32_t pressure = 0x0032d00d;
    const uint32_t off = 0x003c8008;
    const uint8_t sensing_and_release[] = {0x80, 0x80, 0xfe, 0x81, 0x80, 60, 0};
    for (unsigned role = 1; role <= 2; ++role) {
        own_role = (uint8_t)role;
        fill_audio_queue(pressure);

        struct ble_midi_dec decoder = {0};
        assert(ble_midi_dec(&decoder, sensing_and_release, sizeof sensing_and_release, decode_event, NULL));
        assert(oi_w - oi_r == 2);
        own_midi_drain();
        assert(oi_w - oi_r == 2);  /* A full radio queue must leave both events waiting. */

        uint32_t packet, from;
        assert(ble_midi_in(&packet, &from) && packet == pressure);
        own_midi_drain();
        assert(oi_w - oi_r == 1);
        for (unsigned i = 1; i < BQ; ++i)
            assert(ble_midi_in(&packet, &from) && packet == pressure);
        assert(ble_midi_in(&packet, &from) && packet == 0x0000fe0f);
        assert(from == (role == 1 ? TO_BLE_HOST : TO_BLE_DEV));

        own_midi_drain();
        assert(oi_w == oi_r && ble_midi_in(&packet, &from) && packet == off);
        assert(from == (role == 1 ? TO_BLE_HOST : TO_BLE_DEV));
        assert(!ble_midi_in(&packet, &from));
    }

    fill_audio_queue(pressure);
    ble_app_midi_in(0x0000f80f, 0, 0);
    own_midi_drain();
    uint32_t packet, from;
#if FM1B_BLE_MIDI_TIME
    assert(oi_w - oi_r == 1);
    for (unsigned i = 0; i < BQ; ++i)
        assert(ble_midi_in(&packet, &from) && packet == pressure);
    own_midi_drain();
#endif
    assert(ble_midi_in(&packet, &from) && packet == 0x0000f80f && from == TO_BLE_DEV);
    while (ble_midi_in(&packet, &from))
        assert(packet == pressure);
    check_overflow();
    printf("Bluetooth Active Sensing and note-off survive queue pressure in both roles (MIDI timestamp mode %d).\n",
           FM1B_BLE_MIDI_TIME);
    puts("A dropped note-off retires only the affected Bluetooth stream's older packets.");
}
"""


def between(source, start, end):
    return source[source.index(start):source.index(end, source.index(start))]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fm1_base", type=Path, help="Local fm1-base checkout used to build the firmware")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="fmpm-ble-midi-") as temporary:
        directory = Path(temporary)
        platform = directory / "platform"
        stage_platform(args.fm1_base, platform)
        radio = (platform / "device/radio.c").read_text()
        own = (platform / "device/bt_own.c").read_text()
        api = (platform / "device/plat_fm1.c").read_text()
        source = directory / "ble_midi.c"
        source.write_text('''#include <assert.h>
#include <stdio.h>
#include "ble_midi.h"
#include "ble_time.h"
#define FM1_TICKS_PER_US 24u
#define FM1B_BLE_OWN 1
#define TO_BLE_HOST 2u
#define TO_BLE_DEV 8u
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
static uint32_t ble_rx_count;
static uint32_t shim_ms(void) { return 1000; }
static uint32_t fm1_ticks(void) { return shim_ms() * 1000u * FM1_TICKS_PER_US; }
static uint32_t irq_save(void) { return 1u; }
static void irq_restore(uint32_t flags) { assert(flags == 1u); }
''' + between(radio, "#define BQ", "/* out: every message")
            + between(own, "#define IQ", "static volatile uint32_t own_events")
            + between(own, "BLE_API void ble_app_midi_in", "BLE_API void ble_app_state")
            + between(api, "uint32_t plat_ble_midi_lost(void)", "#ifdef APP_USB_HOST_NAME")
            + "static void own_midi_drain(void) {\n"
            + between(own, "    if (own_loss_pending[0] || own_loss_pending[1])",
                      "    for (l = 0; l < BLINKS; l++)")
            + "}\n" + CHECK)
        ble = platform / "bt/ble"
        runner = directory / "ble_midi"
        for timed in (0, 1):
            subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O1", "-I", ble,
                            f"-DFM1B_BLE_MIDI_TIME={timed}", source,
                            ble / "ble_midi.c", ble / "ble_time.c", "-o", runner], check=True)
            subprocess.run([runner], check=True)


if __name__ == "__main__":
    main()
