# VLFM1 in the browser

Open the [VLFM1 browser tools](https://going-digital.github.io/VLFM1/) and select your local VLFM1 build **89351DDE**. You can use that package as-is or replace its preset banks from your own VL-70m ROM. The site verifies the base package's SHA-256 before enabling either action.

## Build from a VL-70m ROM

1. Select build **89351DDE** as the base package. It supplies the FM-1 application, updater, effects and demo data.
2. Select your raw 1 MiB VL-70m ROM dump and the original `BEST-OF.LIB` from the Best of the Windlist page. [Norton Music](https://www.nortonmusic.com/VL70-m.html)
3. Select **Build VLFM1 firmware**. The builder keeps both 128-voice banks in the ROM's order, then appends the 37 Windlist voices in the published order. It verifies all 293 decoded records and the package checksums. You can start the emulator, install the result, or download it.

All three inputs stay in the browser. CPU-order and word-swapped dumps of the supported ROM revision both work, including images with changes inside its preset banks. The template's compressed bank slot holds 233,756 bytes. Larger banks need a native build. [Build instructions](BUILDING.md)

Effect settings outside the base package's presets use the firmware's parameter-based fallback. The builder lists the affected presets. For a downloaded converted image, keep the three inputs so you can reproduce it in the browser, including when resuming an interrupted update.

## Play the firmware

Select **Start emulator** to boot the package in [fm1-emu](https://github.com/joakimeriksson/fm1-emu). Play the on-screen panel or focus it and use the computer keyboard. To use a wind controller, select **Connect MIDI controller** and choose its MIDI input. The firmware's own MIDI channel and breath settings apply.

The browser emulates the FM-1 at 240 MHz. It can exercise the panel, MIDI and audio, while the physical 360 MHz FM-1 is needed for timing and hardware features such as Bluetooth. Emulated settings and Custom states are cleared when you stop the emulator.

## Install over USB MIDI

Use Chrome or Edge over HTTPS or localhost. Connect the FM-1 by USB in device mode. With the package verified, select **Connect over MIDI**, allow SysEx access, and choose the FM-1 port. Select **Install firmware** and confirm the device before writing. Leave the USB cable connected until the FM-1 restarts.

If the Felucca update loader is waiting after an interrupted install, select the same base package or build from the same inputs to resume. A unit running M-VAVE FM1 Open needs the stock recovery procedure first. [Recovery instructions](../USER_MANUAL.md#install-or-update)

## Preview and publish

Run `python3 -m http.server 8000 --bind 127.0.0.1 --directory docs` from the repository root and open [the local page](http://127.0.0.1:8000/). GitHub Pages publishes the `/docs` folder of the `main` branch. Changing the base build requires updating its pinned package hash and verifying the application layout, bank size and checksums. [Package layout](rom-package.js)

[Emulator source and license](vendor/fm1-emu/SOURCE.md) · [Installer source and license](vendor/fm1-base/SOURCE.md) · [Compressor source and licenses](vendor/salvador/SOURCE.md)
