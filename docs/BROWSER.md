# VLFM1 in the browser

Open the [VLFM1 browser tools](https://going-digital.github.io/VLFM1/#build) with a VL-70m ROM or saved MIDI voice set and `BEST-OF.LIB`. The browser builds a single FM-1 package for emulation, USB MIDI installation, or download.

## Build from a VL-70m ROM

1. Select your raw 1 MiB VL-70m ROM dump and the original `BEST-OF.LIB` from the Best of the Windlist page. [Norton Music](https://www.nortonmusic.com/VL70-m.html)
2. Select **Build VLFM1 firmware**. The builder keeps both 128-voice banks in the ROM's order, then appends the 37 Windlist voices in the published order. It verifies all 293 decoded records and the package checksums and extracts all ten onboard demos.
3. Start the emulator, install the result, or download the `.fwsc`.

The ROM and library stay on your computer. CPU-order and word-swapped dumps of the supported ROM revision both work, including images with changes inside its preset banks. The ROM-only scaffold on GitHub holds blank data slots. The compressed presets and the decoded demo scores and temporary voices share a 384 KiB slot. The browser fills those slots and generates the DSP startup and pressure data locally. [Scaffold source and licenses](rom-only/SOURCE.md)

The experimental 360 MHz ROM-only profile uses reconstructed startup and a lightweight stereo room reverb for live voices and demos. Press **SEQ**, turn **SELECT** to choose a demo, then press **PLAY/STOP**. The full-effects profile uses capture-based effects, so it can sound different.

### Optional full-effects profile

Open **Use an existing full-effects package** and select your local `5A6D39DD` package to use the larger-text UI, synth startup, effects, factory Internal setups and demos from that build. The older `89351DDE` package is also supported. The browser verifies the package SHA-256 and uses its 233,756-byte preset slot. Effect settings outside the base package's presets can use the firmware's parameter-based fallback and the builder lists the affected presets. The ROM-only build has more space for edited presets and reconstructs the Internal setups from the selected ROM. You can also play or install a supported existing package directly by leaving the ROM and library fields empty.

Keep the inputs to reproduce any downloaded converted image in the browser, including when resuming an interrupted update.

## Build from a MIDI bank capture

### Capture in Chrome or Edge

1. Connect both Yamaha DIN ports to a standard USB MIDI interface. Use the VL-70m's **MIDI OUT**, put it in **VOICE** mode and save any unsaved voice edits.
2. Under **Capture both VL-70m preset banks**, select **Connect to MIDI interface** and grant SysEx access. Select the input from the Yamaha and the output to it. Enter the receive channel and Device Number shown on the Yamaha.
3. Select **Capture 256 presets**. The browser verifies the Yamaha identity, checks the bank and program on every recall, and validates each reply. Capture takes several minutes. Select **Save voice set** when it finishes.
4. Choose the saved `.syx` under **Preset and Windlist files**, add `BEST-OF.LIB` and a supported local full-effects base package, then build.

When a standard MIDI interface filters the stock Andean dump, the browser temporarily normalizes two fields in the Yamaha's working voice, checks the resulting Element against the known stock fingerprint, and saves the valid SysEx reply as received. The final breakpoint changes from key 238 to key 0. Both keys are skipped at that position in the curve, so the change preserves Andean's sound. The browser reselects Andean to discard the temporary edits. If the fingerprint differs, use a ROM dump or the raw serial route below. Use either of those inputs to preserve the exact ROM bytes.

### Capture through a raw serial bridge

1. Put the VL-70m in **VOICE** mode. Connect **MIDI IN** and **MIDI OUT** to a bidirectional DIN MIDI bridge that exposes the raw serial bytes at 31,250 baud. Use the Yamaha's MIDI receive channel and Device Number, both set to 1 by default in the capture tool.
2. Install `pyserial` in your Python environment and run the capture tool from the VLFM1 checkout. Replace the port with your bridge's serial device. The tool recalls each preset, checks the returned program and checksums, and saves the native replies for both banks. It sends no storage commands.

   ```sh
   python3 -m pip install pyserial
   python3 tools/capture_vl70m_bank.py /dev/cu.usbserial vl70m-bank.syx
   ```

3. Select the resulting `.syx` under **Preset and Windlist files**. Select `BEST-OF.LIB` and a supported local full-effects base package, then build.

The raw serial tool preserves high-bit Element bytes by reading the Yamaha's declared frame length. Use this route for modified voices with nonstandard SysEx data. The browser verifies all 256 reconstructed presets plus the 37 Windlist voices before offering the resulting package to the emulator or installer. [Yamaha List Book, MIDI bulk requests](https://data.yamaha.com/files/download/other_assets/7/314687/VL70mG2.pdf#page=32)

The VL-70m emulator returned 3,840 bulk frames across both stock banks. The raw serial capture matched all 256 ROM records and reproduced package `89351DDE` with Windlist. The Web MIDI capture preserves the original records for the other 255 voices. Andean's temporary edits and recall were verified against the emulated Yamaha firmware. A physical VL-70m capture and replacement-ROM verification remain open.

## Edit and merge voices

1. Under **Voice library**, load a supported VL-70m ROM as the base. It supplies the two 128-slot preset banks and the tables needed to build firmware. Add `BEST-OF.LIB` to initialize **Bank 3**.
2. Add another ROM, a Yamaha voice library or Custom SysEx dump, or a saved `.vlbank` or `.vlvoice`. To capture Yamaha presets over MIDI, use **Capture 256 presets**, then **Open captured presets in voice library**. For Custom voices, select **Receive Yamaha Custom dump**, then send a Custom dump from the VL-70m’s **UTIL → DUMPOUT → CUSTOM** menu. Save any unsaved Yamaha edits before recalling presets.
3. Select a voice in the library. Change names, performance settings and controllers under **Voice and performance parameters**. Use **Physical model and breakpoints** for the driver, reed, envelopes and other Element settings. Select **Apply model edits** to write the changes to the library voice. [Model editor source](vendor/vl-model/SOURCE.md)
4. Choose a destination and copy a single voice or a complete bank starting at that slot. The firmware has two banks of 128 presets and 37 slots in **Bank 3**. Save a voice or library bank locally to reopen it later.
5. Select **Save edited Yamaha ROM** to export the two preset banks inside a copy of the base ROM, in the base ROM’s byte order. Select **Build firmware from these banks** to include the edited presets and Windlist in a VLFM1 package. Play or install that package from the same page.

### Read from an FM-1

Connect the FM-1 in USB device mode with a ROM-only build that supports voice export. Under **Transfer voices over USB MIDI**, select the FM-1 input and output, then choose a bank and program. Reading a voice or whole bank leaves the playing preset selected. Empty Custom slots are skipped. Browser-built ROM-only firmware initializes unwritten Internal slots with the 64 Yamaha factory setups reconstructed from the local ROM. **Internal (portable FM-1 voice)** includes the referenced model and supports Windlist-based slots. Save a `.vlbank` or `.vlvoice` to preserve the complete contents of a portable voice, including any FM-1 extensions.

Yamaha ROM slots and VLFM1 factory slots use native Yamaha records. Copying an extended Custom voice into a factory bank prompts before using its native record. The source voice keeps its extensions. ROM exports contain the two Yamaha preset banks. The separate Windlist bank is included in the FM-1 package.

### Back up and restore Yamaha INTERNAL slots

Use the [Voice library](https://going-digital.github.io/VLFM1/#voices) to transfer a slot or all 64 slots between a VL-70m and VLFM1. Connect the VL-70m in **VOICE** mode through a bidirectional USB MIDI interface, or connect the FM-1 directly in USB device mode. On VLFM1, enable **Receive SysEx** in **GLO → MIDI Setup** and select **All** or the matching Yamaha device number.

| To | In the Voice library |
| --- | --- |
| Open a `.syx` file | Choose the file under **Add voice files or other ROMs**. A ROM is optional. |
| Save to a `.syx` file | Select an INTERNAL entry and choose **Save INTERNAL slot (.syx)**. **Save 64-slot INTERNAL bank (.syx)** is available when all 64 slots are present. |
| Read from an instrument | Under **Transfer voices over USB MIDI**, connect MIDI, select the input and output, choose **Yamaha INTERNAL SysEx**, and enter the instrument’s device number. Set **Program** to a slot and choose **Read voice**, or choose **Read entire bank**. |
| Receive a Yamaha panel dump | Select the Yamaha’s MIDI input and device number, choose **Receive INTERNAL dump**, then send one slot or **ALL** via **UTIL → DUMPOUT → INTERNL** on the VL-70m. |
| Write to an instrument | Select the source entry, the destination MIDI ports and device number, and **Yamaha INTERNAL SysEx**. For a single slot, set the destination **Program** and choose **Send selected voice to slot**. **Send all 64 slots** uses the addresses in the dump. Confirm the overwrite. The librarian reads each slot back after writing. Changes already sent can remain saved if you cancel or a transfer fails. |

Native INTERNAL records contain performance settings and references to Preset 1, Preset 2, or a Yamaha Custom model. Use the same preset ROM and load any referenced Custom models on the destination before restoring. Choose **Internal (portable FM-1 voice)** to back up an FM-1 slot that references Windlist. [Yamaha VL70-m List Book, bulk request and Table 11](https://data.yamaha.com/files/download/other_assets/7/314687/VL70mG2.pdf#page=32)

## Play the firmware

Select **Start emulator** to boot the package in [fm1-emu](https://github.com/joakimeriksson/fm1-emu). Play the on-screen panel or focus it and use the computer keyboard. To use a wind controller, select **Connect MIDI controller** and choose its MIDI input. The firmware's own MIDI channel and breath settings apply.

The browser emulates the FM-1 at 240 MHz. It can exercise the panel, MIDI and audio, while the physical 360 MHz FM-1 is needed for timing and hardware features such as Bluetooth. Emulated settings and Custom states are cleared when you stop the emulator.

## Install over USB MIDI

Use Chrome or Edge over HTTPS or localhost. Connect the FM-1 by USB in device mode. With the package verified, select **Connect over MIDI**, allow SysEx access, and choose the FM-1 port. Select **Install firmware** and confirm the device before writing. Leave the USB cable connected until the FM-1 restarts.

If the Felucca update loader is waiting after an interrupted install, build from the same inputs to resume. For an existing full-effects package installed as-is, select that same package. A unit running M-VAVE FM1 Open needs the stock recovery procedure first. [Recovery instructions](../USER_MANUAL.md#install-or-update)

## Preview and publish

Run `python3 -m http.server 8000 --bind 127.0.0.1 --directory docs` from the repository root and open [the local page](http://127.0.0.1:8000/). GitHub Pages publishes the `/docs` folder of the `main` branch. Rebuild the scaffold and its slot manifest together when changing the ROM-only profile. [Scaffold build instructions](rom-only/SOURCE.md)

[Emulator source and license](vendor/fm1-emu/SOURCE.md) · [Installer source and license](vendor/fm1-base/SOURCE.md) · [Compressor source and licenses](vendor/salvador/SOURCE.md)
