# VLFM1 ROM-only build inputs

The scaffold is linked from this project's [ROM-only profile](https://github.com/going-digital/VLFM1/tree/main/profiles/rom-only) using [the template builder](https://github.com/going-digital/VLFM1/blob/main/tools/build_rom_template.py). The build checks every patch, demo, controller, pressure and DSP data slot for zeros before export. The browser reads the supported ROM's demo directory and scores and reconstructs temporary voices from the scores' MIDI setup messages. It also reconstructs the 64 factory Internal setups from the ROM's Factory Set tables. The downloaded scaffold reserves space for the compressed presets, demos, and Internal setups in the shared flash slot. Its Internal offset is zero until the browser installs those assets locally. It fills the remaining slots from local inputs and the project's reconstruction functions, then writes the update package identity and checksums.

The platform code and firmware updater come from the versions in the [360 MHz platform notice](https://github.com/going-digital/VLFM1/blob/main/profiles/360/NOTICE.md). The scaffold includes the JieLi AC79 SDK boot and configuration components under [Apache 2.0](licenses/Apache-2.0.txt), plus the platform's own-stack SBC and [micro-ecc](licenses/BSD-2-Clause-micro-ecc.txt) code. See [fm1-base licensing](https://github.com/charlesvestal/fm1-base/blob/2bb8e74f2962475eeeefd5179420bd8d73a3da6c/LICENSING.md) and its [MPL 2.0 license](../vendor/fm1-base/LICENSE). Fonts retain the [Barlow OFL notice](licenses/Barlow-OFL.txt) and [Atkinson Hyperlegible Mono OFL notice](licenses/home_lcd_font-LICENSE.txt).

Build the pressure evaluator with WASI SDK 29 from the repository root.

```sh
"$WASI_SDK/bin/clang" -O3 -ffp-contract=off -nostdlib -Wl,--no-entry -Wl,--strip-all \
  -Wl,--export=rom_pressure_table tools/rom_pressure_table.c -o docs/rom-only/pressure.wasm
```

Use the PI32v2 toolchain, Python environment and pinned platform checkout from the [build instructions](https://github.com/going-digital/VLFM1/blob/main/docs/BUILDING.md). Pass an LLVM `nm` with symbol size support.

```sh
python tools/build_rom_template.py local/deps/fm1-base "$AC79_SDK" \
  "$JIELI_TOOLCHAIN/pi32v2/bin/nm" build/vlfm1-rom-template
```
