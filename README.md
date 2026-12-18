# VLFM1

VLFM1 is a monophonic wind synthesizer for the **M-VAVE FM-1**, written in C. It plays the two Yamaha VL70-m factory preset banks using locally supplied voice data. The FM-1 panel provides wind settings, voice selection, editing, and six saved Custom slots. The primary input is a MIDI wind controller. The built-in keys can also play and audition voices.

- [User manual](USER_MANUAL.md) covers installation, USB mode, controllers, the panel, and Custom voices.
- [Build instructions](docs/BUILDING.md) cover the 360 MHz firmware, the C simulator, and the optional ZX0 bank.
- [Build, play, or install VLFM1 in the browser](https://going-digital.github.io/VLFM1/) using your VL70-m ROM and the Windlist library. The browser extracts all ten onboard demos from your ROM. The optional full-effects package adds the capture-based effects. [Browser instructions](docs/BROWSER.md)
- [MIDI reference](docs/MIDI.md) covers supported Yamaha Native Format edits.
- [Validation and known issues](docs/VALIDATION.md) records which builds passed which tests.
- [Third-party notices](NOTICE.md) records dependency and asset provenance.

The 360 MHz full-effects ZX0 build uses both CPU cores and includes 256 stock presets, 37 Windlist voices, 64 writable Internal slots and six Custom slots. It also includes the onboard demos, USB MIDI and audio, Bluetooth MIDI, and experimental SBC Bluetooth audio. See the [timing results by build](docs/VALIDATION.md) for cold preset recall, sustained breath and onboard demos.

The current full-effects build is `5A6D39DD`, with larger text throughout the panel interface. The [browser tools](https://going-digital.github.io/VLFM1/) also build an updated ROM-only profile from your local ROM and BEST-OF.LIB, or accept the matching locally built full-effects package for emulation and installation.

Yamaha ROM dumps, generated voice and demo data, and packaged firmware are local build inputs or outputs. The repository contains the C source, generators, and the reproducible staging profile. VLFM1 is an independent project for M-VAVE hardware. [FM-1 hardware reference](https://github.com/daviddwlee84/M-VAVE_FM-1) · [fm1-base](https://github.com/charlesvestal/fm1-base)
