# VLFM1 in the browser

Open the [VLFM1 browser tools](https://going-digital.github.io/VLFM1/) and select your local VLFM1 `.fwsc` file. Both tools currently accept build **89351DDE**, the 360 MHz build with both stock banks and Windlist. The site verifies the complete file against the build's SHA-256 before enabling either action. The package stays on your computer.

## Play the firmware

Select **Start emulator** to boot the package in [fm1-emu](https://github.com/joakimeriksson/fm1-emu). Play the on-screen panel or focus it and use the computer keyboard. To use a wind controller, select **Connect MIDI controller** and choose its MIDI input. The firmware's own MIDI channel and breath settings apply.

The browser emulates the FM-1 at 240 MHz. It can exercise the panel, MIDI and audio, while the physical 360 MHz FM-1 is needed for timing and hardware features such as Bluetooth. Emulated settings and Custom states are cleared when you stop the emulator.

## Install over USB MIDI

Use Chrome or Edge over HTTPS or localhost. Connect the FM-1 by USB in device mode. With the package verified, select **Connect over MIDI**, allow SysEx access, and choose the FM-1 port. Select **Install firmware** and confirm the device before writing. Leave the USB cable connected until the FM-1 restarts.

If the Felucca update loader is waiting after an interrupted install, select the same approved package to resume. A unit running M-VAVE FM1 Open needs the stock recovery procedure first. [Recovery instructions](../USER_MANUAL.md#install-or-update)

## Preview and publish

Run `python3 -m http.server 8000 --bind 127.0.0.1 --directory docs` from the repository root and open [the local page](http://127.0.0.1:8000/). GitHub Pages publishes the `/docs` folder of the `main` branch. When approving a new build, record its full package SHA-256 in [firmware.js](firmware.js) and update the supported build shown on the site. Only distribute packages whose bundled data has been cleared for redistribution.

[Emulator source and license](vendor/fm1-emu/SOURCE.md) · [Installer source and license](vendor/fm1-base/SOURCE.md)
