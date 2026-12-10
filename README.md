# VLFM1

VLFM1 is a monophonic wind synthesizer for the **M-VAVE FM-1**, written in C. It plays the two Yamaha VL70-m factory preset banks using locally supplied voice data. The FM-1 panel provides wind settings, voice selection, editing, and six saved Custom slots. The primary input is a MIDI wind controller. The built-in keys can also play and audition voices.

- [User manual](USER_MANUAL.md) covers installation, USB mode, controllers, the panel, and Custom voices.
- [Build instructions](docs/BUILDING.md) cover the 360 MHz firmware, the C simulator, and the optional ZX0 bank.
- [Build, play, or install VLFM1 in the browser](https://going-digital.github.io/VLFM1/) using your VL70-m ROM and the Windlist library. The browser extracts all ten onboard demos from your ROM. The optional full-effects package adds the capture-based effects. [Browser instructions](docs/BROWSER.md)
- [MIDI reference](docs/MIDI.md) covers supported Yamaha Native Format edits.
- [Validation and known issues](docs/VALIDATION.md) records which builds passed which tests.
- [Third-party notices](NOTICE.md) records dependency and asset provenance.

The 360 MHz stock-bank profile uses both CPU cores. It provides 64 writable Internal slots and six Custom slots. With the full local inputs, it includes the onboard demos, the effect engine, USB MIDI and audio, Bluetooth MIDI, and experimental SBC Bluetooth audio. The optional ZX0 profile keeps the 256 stock presets and adds 37 Windlist voices. Cold preset changes immediately followed by a note can underrun in that profile on a physical FM-1.

Yamaha ROM dumps, generated voice and demo data, and packaged firmware are local build inputs or outputs. The repository contains the C source, generators, and the reproducible staging profile. VLFM1 is an independent project for M-VAVE hardware. [FM-1 hardware reference](https://github.com/daviddwlee84/M-VAVE_FM-1) · [fm1-base](https://github.com/charlesvestal/fm1-base)
