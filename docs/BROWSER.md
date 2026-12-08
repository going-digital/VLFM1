# VLFM1 in the browser

Open the [VLFM1 browser tools](https://going-digital.github.io/VLFM1/#build) with your VL-70m ROM and `BEST-OF.LIB`. The browser builds a single FM-1 package for emulation, USB MIDI installation, or download.

## Build from a VL-70m ROM

1. Select your raw 1 MiB VL-70m ROM dump and the original `BEST-OF.LIB` from the Best of the Windlist page. [Norton Music](https://www.nortonmusic.com/VL70-m.html)
2. Select **Build VLFM1 firmware**. The builder keeps both 128-voice banks in the ROM's order, then appends the 37 Windlist voices in the published order. It verifies all 293 decoded records and the package checksums.
3. Start the emulator, install the result, or download the `.fwsc`.

The ROM and library stay on your computer. CPU-order and word-swapped dumps of the supported ROM revision both work, including images with changes inside its preset banks. The ROM-only scaffold on GitHub holds blank data slots and gives the compressed bank 352 KiB. The browser fills the synth tables, controller curves and voices from your files and generates the DSP startup and pressure data locally. [Scaffold source and licenses](rom-only/SOURCE.md)

The experimental 360 MHz ROM-only profile uses reconstructed startup and a lightweight stereo room reverb. It keeps the voice editor, external MIDI control and the FM-1 audio outputs. The capture-based effects and onboard demos are features of the full-effects profile. The two profiles can sound different.

### Optional full-effects profile

Open **Use an existing full-effects package** and select your local `89351DDE` package to use its synth startup, effects and demos with the ROM build. The browser verifies its SHA-256 and uses its 233,756-byte preset slot. Effect settings outside the base package's presets use the firmware's parameter-based fallback and the builder lists the affected presets. You can also play or install the existing package directly by leaving the ROM and library fields empty.

Keep the inputs to reproduce any downloaded converted image in the browser, including when resuming an interrupted update.

## Play the firmware

Select **Start emulator** to boot the package in [fm1-emu](https://github.com/joakimeriksson/fm1-emu). Play the on-screen panel or focus it and use the computer keyboard. To use a wind controller, select **Connect MIDI controller** and choose its MIDI input. The firmware's own MIDI channel and breath settings apply.

The browser emulates the FM-1 at 240 MHz. It can exercise the panel, MIDI and audio, while the physical 360 MHz FM-1 is needed for timing and hardware features such as Bluetooth. Emulated settings and Custom states are cleared when you stop the emulator.

## Install over USB MIDI

Use Chrome or Edge over HTTPS or localhost. Connect the FM-1 by USB in device mode. With the package verified, select **Connect over MIDI**, allow SysEx access, and choose the FM-1 port. Select **Install firmware** and confirm the device before writing. Leave the USB cable connected until the FM-1 restarts.

If the Felucca update loader is waiting after an interrupted install, build from the same inputs to resume. For an existing full-effects package installed as-is, select that same package. A unit running M-VAVE FM1 Open needs the stock recovery procedure first. [Recovery instructions](../USER_MANUAL.md#install-or-update)

## Preview and publish

Run `python3 -m http.server 8000 --bind 127.0.0.1 --directory docs` from the repository root and open [the local page](http://127.0.0.1:8000/). GitHub Pages publishes the `/docs` folder of the `main` branch. Rebuild the scaffold and its slot manifest together when changing the ROM-only profile. [Scaffold build instructions](rom-only/SOURCE.md)

[Emulator source and license](vendor/fm1-emu/SOURCE.md) · [Installer source and license](vendor/fm1-base/SOURCE.md) · [Compressor source and licenses](vendor/salvador/SOURCE.md)
