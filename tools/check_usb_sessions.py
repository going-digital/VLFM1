#!/usr/bin/env python3
"""Exercise the staged USB and TRS MIDI loss handling with the BSP's mock controller."""

import argparse
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from build_fm1 import stage_platform


SUPPORT = r"""
#include "performance.h"
#define FMPM_VOICE_EDIT_PACKET app_voice_edit_packet
uint32_t app_voice_edit_packet(const uint8_t *frame, uint32_t size);
#define FMPM_CUSTOM_USB_RESET app_custom_usb_reset
void app_custom_usb_reset(void);
void app_sysex_byte(uint8_t byte);
#define main bsp_test_main
#include "usb_host_test.c"
#undef main
#define FM1B_TRS 1
#include "midi_uart.c"

enum { PORT_USB, PORT_BLE, PORT_TRS };
#define TO_USB 1u
#define MIDI_IN_T(t) ((void)0)
static uint32_t midi_in_from;
static int ble_midi_in(uint32_t *packet, uint32_t *from) { (void)packet; (void)from; return 0; }
static struct fmpm_custom_bulk_reader fmpm_custom_reader;
static struct fmpm_custom_voice fmpm_custom_pending[FMPM_CUSTOM_SLOTS];
static volatile uint8_t fmpm_custom_ready;
static bool fmpm_editor_owns_slot(unsigned slot) { (void)slot; return false; }
static void midi_counted(int port, int direction, uint32_t packet)
{
    (void)port; (void)direction; (void)packet;
}
"""

CHECKS = r"""
static void endpoint_midi(uint32_t packet)
{
    uint32_t previous = usb.rx_pkts;
    for (unsigned i = 0; i < 4; ++i)
        ep1rx[i] = (uint8_t)(packet >> (8 * i));
    regs[1][S_RXCSR1] = 1;
    regs[1][S_RXCOUNT1] = 4;
    common[S_INTRRX1] = 2;
    usb_poll();
    common[S_INTRRX1] = 0;
    assert(usb.rx_pkts == previous + 1 && !usb.rx_pend);
    regs[1][S_RXCSR1] = 0;
}

static void reuse_usb_slots(uint32_t packet)
{
    // Reuse slots previously occupied by USB, including across counter wrap.
    mi_r = mi_w = UINT32_MAX - 1 - MQ;
    for (unsigned i = 0; i < MQ; ++i)
        assert(midi_enqueue(packet, 1));
    mi_r = mi_w;
}

static void trs_note_off(void)
{
    um_byte(0x80);
    um_byte(60);
    um_byte(0);
}

static void check_recovery(uint32_t new_note)
{
    int port;
    uint32_t packet;
    // The next session queued a note before the audio consumer saw the loss.
    assert(plat_usb_lost() && !plat_usb_lost());
    assert(plat_midi_in(&packet, &port) && port == PORT_TRS && packet == 0x003c8008);
    assert(plat_midi_in(&packet, &port) && port == PORT_USB && packet == new_note);
    assert(!plat_midi_in(&packet, &port));
}

static void check_device(uint32_t old_note, uint32_t new_note, uint32_t sensing)
{
    for (unsigned ending = 0; ending < 4; ++ending) {
        usb_start();
        t_setup(0, 9, 1, 0, 0);
        assert(usb.config && t_acked());
        midi_usb_lost = usb.suspended = usb.frame_same = 0;
        usb.frame = 0;
        common[S_FRAME1] = 0;
        reuse_usb_slots(old_note);
        endpoint_midi(old_note);
        trs_note_off();
        endpoint_midi(sensing);
        endpoint_midi(0x1043f004);
        endpoint_midi(0x00085704);
        assert(mi_w == 1);

        if (ending == 0) {
            for (unsigned poll = 0; poll < 200 && !midi_usb_lost; ++poll)
                usb_poll();
        } else if (ending == 1) {
            t_setup(0, 9, 0, 0, 0);
            assert(t_acked());
        } else {
            common[S_INTRUSB] = ending == 2 ? 1u : 4u;
            usb_poll();
            common[S_INTRUSB] = 0;
        }
        assert(midi_usb_lost && midi_usb_end == 1);
        endpoint_midi(old_note);
        assert(mi_w == midi_usb_end);

        if (usb.suspended) {
            common[S_FRAME1]++;
            common[S_INTRUSB] = 2;
            usb_poll();
            common[S_INTRUSB] = 0;
        } else {
            t_setup(0, 9, 1, 0, 0);
            assert(t_acked());
        }
        endpoint_midi(0xf7501d07);
        endpoint_midi(new_note);
        assert(mi_w == 2 && midi_usb_end == 1);

        check_recovery(new_note);
        usb_detach();
    }
}

static void check_host(uint32_t old_note, uint32_t new_note, uint32_t sensing)
{
    connect(KBD);
    host_on();
    assert(enumerate() && plat_usb_lost());
    reuse_usb_slots(old_note);
    push_packet(old_note);
    poll_n(4);
    trs_note_off();
    push_packet(sensing);
    poll_n(4);
    assert(mi_w == 1);

    bus_dead = 1;
    line_state = 0;
    poll_n(40);
    assert(!uh.run && uh.fault);
    fm1_ms += 20;
    usb_host_task(fm1_ms);
    assert(midi_usb_lost && midi_usb_end == 1);
    for (unsigned i = 0; i < 30; ++i) {
        fm1_ms += 20;
        usb_host_task(fm1_ms);
    }
    bus_dead = 0;
    bus_reset();
    line_state = 2;
    assert(enumerate());
    push_packet(new_note);
    poll_n(4);
    assert(mi_w == 2 && midi_usb_end == 1);
    check_recovery(new_note);
    usb_host_switch(0);
    usb_host_task(fm1_ms);
    assert(!uh.on);
}

static void check_trs(uint32_t usb_note)
{
    uint32_t packet;
    int port;
    mi_r = mi_w = UINT32_MAX;
    trs_note_off();
    assert(midi_enqueue(usb_note, 1));
    memset((void *)um_ring, 0, sizeof(um_ring));
    uart_midi_take(UM_RING + 1);
    um_byte(0x90);
    um_byte(67);
    um_byte(100);
    assert(plat_trs_lost() && !plat_trs_lost());
    assert(plat_midi_in(&packet, &port) && port == PORT_USB && packet == usb_note);
    assert(plat_midi_in(&packet, &port) && port == PORT_TRS && packet == 0x64439009);
    assert(!plat_midi_in(&packet, &port));

    assert(midi_enqueue(usb_note, 1));
    for (unsigned i = 1; i < MQ; ++i)
        trs_note_off();
    um_byte(0xf8);
    assert(!plat_trs_lost());
    trs_note_off();
    assert(plat_trs_lost() && !plat_trs_lost());
    assert(plat_midi_in(&packet, &port) && port == PORT_USB && packet == usb_note);
    trs_note_off();
    assert(plat_midi_in(&packet, &port) && port == PORT_TRS && packet == 0x003c8008);
    assert(!plat_midi_in(&packet, &port));

    trs_note_off();
    assert(midi_enqueue(usb_note, 1));
    midi_usb_session_ended();
    assert(midi_enqueue(usb_note, 1));
    uart_midi_take(UM_RING + 1);
    trs_note_off();
    assert(plat_trs_lost() && plat_usb_lost());
    assert(plat_midi_in(&packet, &port) && port == PORT_USB && packet == usb_note);
    assert(plat_midi_in(&packet, &port) && port == PORT_TRS && packet == 0x003c8008);
    assert(!plat_midi_in(&packet, &port));
}

static void check_voice_edit_order(void)
{
    static const uint8_t frame[] = {0xf0, 0x43, 0x10, 0x57, 0x08, 0x00, 0x1d, 0x50, 0xf7};
    static const uint8_t depth[] = {0xf0, 0x43, 0x10, 0x57, 0x20, 0x00, 0x18, 0x01, 0x7b, 0xf7};
    static const uint8_t misc[] = {0xf0, 0x43, 0x10, 0x57, 0x09, 0x00, 0x05, 0x02, 0xf7};
    static const uint8_t detune[] = {0xf0, 0x43, 0x10, 0x57, 0x08, 0x00, 0x09, 0x0b, 0x07, 0xf7};
    const uint32_t edit = 0x501df400, recall = 0x0003c00c, note = 0x643c9009;
    uint32_t packet;
    int port;
    usb_start();
    t_setup(0, 9, 1, 0, 0);
    assert(usb.config && t_acked());
    midi_usb_lost = usb.suspended = usb.frame_same = 0;
    common[S_FRAME1] = 0;
    mi_w = mi_r = 0;
    midi_in_overflow = 0;
    endpoint_midi(recall);
    endpoint_midi(0x1043f004);
    endpoint_midi(0x00085704);
    endpoint_midi(0xf7501d07);
    endpoint_midi(note);
    assert(plat_midi_in(&packet, &port) && port == PORT_USB && packet == recall);
    assert(plat_midi_in(&packet, &port) && port == PORT_USB && packet == edit);
    assert(plat_midi_in(&packet, &port) && port == PORT_USB && packet == note);

    endpoint_midi(0x1043f004);
    endpoint_midi(0x00205704);
    endpoint_midi(0x7b011804);
    endpoint_midi(0x0000f705);
    assert(plat_midi_in(&packet, &port) && port == PORT_USB && packet == 0xfb18f402);
    endpoint_midi(0x1043f004);
    endpoint_midi(0x00095704);
    endpoint_midi(0xf7020507);
    assert(plat_midi_in(&packet, &port) && port == PORT_USB && packet == 0x0205f401);
    endpoint_midi(0x1043f004);
    endpoint_midi(0x00085704);
    endpoint_midi(0x070b0904);
    endpoint_midi(0x0000f705);
    assert(plat_midi_in(&packet, &port) && port == PORT_USB && packet == 0xb709f400);
    assert(!plat_midi_in(&packet, &port));

    /* A channel message aborts the unfinished frame. A trailing EOX cannot complete it. */
    endpoint_midi(0x1043f004);
    endpoint_midi(0x00085704);
    endpoint_midi(recall);
    endpoint_midi(0xf7501d07);
    assert(plat_midi_in(&packet, &port) && packet == recall);
    assert(!plat_midi_in(&packet, &port));

    um_byte(0xc0);
    um_byte(3);
    for (unsigned i = 0; i < sizeof frame; ++i) {
        if (i == 7)
            um_byte(0xf8);
        um_byte(frame[i]);
    }
    um_byte(0x90);
    um_byte(60);
    um_byte(100);
    assert(plat_midi_in(&packet, &port) && port == PORT_TRS && packet == recall);
    assert(plat_midi_in(&packet, &port) && port == PORT_TRS && packet == 0x0000f80f);
    assert(plat_midi_in(&packet, &port) && port == PORT_TRS && packet == edit);
    assert(plat_midi_in(&packet, &port) && port == PORT_TRS && packet == note);
    assert(!plat_midi_in(&packet, &port));

    for (unsigned i = 0; i < sizeof depth; ++i)
        um_byte(depth[i]);
    assert(plat_midi_in(&packet, &port) && port == PORT_TRS && packet == 0xfb18f402);
    for (unsigned i = 0; i < sizeof misc; ++i)
        um_byte(misc[i]);
    assert(plat_midi_in(&packet, &port) && port == PORT_TRS && packet == 0x0205f401);
    for (unsigned i = 0; i < sizeof detune; ++i)
        um_byte(detune[i]);
    assert(plat_midi_in(&packet, &port) && port == PORT_TRS && packet == 0xb709f400);
    assert(!plat_midi_in(&packet, &port));

    for (unsigned i = 0; i + 1 < sizeof frame; ++i)
        um_byte(frame[i]);
    uart_midi_take(UM_RING + 1);
    um_byte(0xf7);
    assert(!plat_midi_in(&packet, &port));

    /* USB and TRS both apply the configured Yamaha device before queuing edits. */
    struct fmpm_controller_setup setup = {.receive_sysex = 1, .device = 2};
    fmpm_publish_sysex_setup(&setup);
    endpoint_midi(0x1043f004);
    endpoint_midi(0x00005704);
    endpoint_midi(0xf7021007);
    assert(!plat_midi_in(&packet, &port));
    endpoint_midi(0x1243f004);
    endpoint_midi(0x00005704);
    endpoint_midi(0xf7021007);
    assert(plat_midi_in(&packet, &port) && port == PORT_USB && packet == 0x0210f902);
    const uint8_t reset[] = {0xf0, 0x43, 0x12, 0x4c, 0, 0, 0x7e, 0, 0xf7};
    for (unsigned i = 0; i < sizeof reset; ++i)
        um_byte(reset[i]);
    assert(plat_midi_in(&packet, &port) && port == PORT_TRS && packet == 0x007ef902);
    fmpm_publish_sysex_setup(&fmpm_controller_defaults);
    usb_detach();
}

static void bulk_usb(unsigned region, unsigned size)
{
    uint8_t frame[FMPM_ELEMENT_BYTES + 11] = {
        0xf0, 0x43, 0, 0x57, (uint8_t)(size >> 7), (uint8_t)(size & 127),
        (uint8_t)region, 0, 5,
    };
    frame[size + 8] = 42; /* Last payload byte is beyond the platform's short-frame buffer. */
    frame[size + 9] = (uint8_t)(-(frame[4] + frame[5] + region + 5 + 42) & 127);
    frame[size + 10] = 0xf7;
    unsigned length = size + 11;
    for (unsigned at = 0; at < length; at += 3) {
        unsigned remaining = length - at;
        unsigned count = remaining >= 3 ? 3 : remaining;
        uint32_t packet = remaining > 3 ? 4 : 4 + count;
        for (unsigned i = 0; i < count; ++i)
            packet |= (uint32_t)frame[at + i] << (8 * (i + 1));
        common[S_FRAME1]++; /* Keep the mock USB clock running during the long transfer. */
        endpoint_midi(packet);
    }
}

static void check_custom_usb_session(void)
{
    unsigned common = FMPM_PATCH_BYTES - FMPM_ELEMENT_BYTES;
    usb_start();
    t_setup(0, 9, 1, 0, 0);
    assert(usb.config && t_acked());
    struct fmpm_controller_setup setup = {.receive_sysex = 0, .device = FMPM_MIDI_ALL};
    fmpm_publish_sysex_setup(&setup);
    bulk_usb(0x30, common);
    assert(fmpm_custom_pending[5].received == 0);
    setup.receive_sysex = 1;
    setup.device = 2;
    fmpm_publish_sysex_setup(&setup);
    bulk_usb(0x30, common);
    assert(fmpm_custom_pending[5].received == 0);
    fmpm_publish_sysex_setup(&fmpm_controller_defaults);
    bulk_usb(0x30, common);
    assert(fmpm_custom_pending[5].received == 1 && fmpm_custom_ready == 0);
    t_setup(0, 9, 0, 0, 0);
    assert(!usb.config && fmpm_custom_pending[5].received == 0);
    t_setup(0, 9, 1, 0, 0);
    assert(usb.config && t_acked());
    bulk_usb(0x31, FMPM_ELEMENT_BYTES);
    assert(fmpm_custom_pending[5].received == 2 && fmpm_custom_ready == 0);
    bulk_usb(0x30, common);
    assert(fmpm_custom_ready == 32 && fmpm_custom_pending[5].record[FMPM_PATCH_BYTES - 1] == 42);
    usb_detach();
}

int main(void)
{
    const uint32_t old_note = 0x643c9009, new_note = 0x64439009, sensing = 0x0000fe0f;
    check_host(old_note, new_note, sensing);
    check_device(old_note, new_note, sensing);
    check_trs(old_note);
    check_voice_edit_order();
    check_custom_usb_session();
    assert(uh_midi_ok(sensing) == sensing);
    puts("USB device loss and hosted-controller unplug preserve the TRS note-off and new USB note.");
    puts("TRS overrun, full queue and overlapping USB loss preserve unrelated and fresh packets.");
    puts("USB and TRS keep complete Yamaha edits ordered with channel messages.");
    puts("USB forwards a complete Custom Element and discards incomplete pairs on disconnect.");
    return 0;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fm1_base", type=Path, help="Local fm1-base checkout used to build the firmware")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="fmpm-usb-test-") as temporary:
        directory = Path(temporary)
        platform = directory / "platform"
        stage_platform(args.fm1_base, platform)
        implementation = (platform / "device/plat_fm1.c").read_text()
        receive = implementation[implementation.index("static uint32_t midi_usb_old_packets,"):
                                 implementation.index("void plat_midi_send(")]
        lost = implementation[implementation.index("int plat_usb_lost(void)"):
                              implementation.index("#ifdef APP_USB_HOST_NAME")]
        source, runner = directory / "usb_session.c", directory / "usb_session"
        project = Path(__file__).resolve().parent.parent
        bsp = platform / "bsp"
        mock = bsp / "tests/usb_host_test.c"
        mock_source = mock.read_text()
        sysex_hook = "#define FELUCCA_SYSEX_BYTE(b) "
        if mock_source.count(sysex_hook) != 1:
            raise ValueError("Missing SysEx byte hook in the BSP USB test")
        mock.write_text(mock_source.replace(
            sysex_hook, sysex_hook + "(app_sysex_byte(b)), "))
        app = (project / "fm1/app.c").read_text()
        edit_packet = app[app.index("enum { FMPM_VOICE_EDIT_STATUS"):app.index('#include "controller_sysex.inc"')]
        custom_input = app[app.index("void app_custom_usb_reset"):app.index("static bool fmpm_valid_custom")]
        decoder = (project / "fm1/controller_sysex.inc").read_text().split("static void fmpm_system_edit")[0]
        config = (project / "fm1/controller.inc").read_text().split("static void fmpm_configure_breath")[0]
        custom_input = custom_input.replace('#include "controller.inc"', config)
        custom_input = custom_input.replace(
            "static void fmpm_internal_enqueue(const struct fmpm_custom_block *block);",
            "static void fmpm_internal_enqueue(const struct fmpm_custom_block *block) { (void)block; }")
        settings = '#include "controller.h"\n' + app[app.index("static volatile uint8_t fmpm_sysex_device"):
                                                             app.index("struct fmpm_wind_value")]
        source.write_text(SUPPORT + receive + lost + settings + custom_input + edit_packet + decoder + CHECKS)
        firmware = project / "firmware"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O1", "-I", bsp / "chip",
                        "-I", bsp / "tests", "-I", bsp / "tests/stub", "-I", platform / "device",
                        "-I", firmware, "-I", project / "fm1", source, *(firmware / name for name in
                                                  ("performance.c", "internal_voice.c", "preset.c", "patch_bank.c", "custom_voice.c")),
                        "-o", runner], check=True)
        subprocess.run([runner], check=True)


if __name__ == "__main__":
    main()
