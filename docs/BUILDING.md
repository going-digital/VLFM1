# Build VLFM1

The FM-1 firmware and desktop simulator use the C renderer. The target package needs a PI32v2 toolchain and JieLi's AC79 packaging inputs. The renderer needs local data from the matching Yamaha VL70-m ROM.

## Set up the platform

Install Git, Python 3.11 or later, a C compiler, and liblz4. Use Homebrew's `lz4` package on macOS or `liblz4-dev` on Debian and Ubuntu. Use Python's virtual environment for the build and USB tools.

```sh
python3 -m venv .venv
. .venv/bin/activate
python -m pip install Pillow mido python-rtmidi
mkdir -p local/deps
git clone https://github.com/charlesvestal/fm1-base.git local/deps/fm1-base
git -C local/deps/fm1-base checkout 2bb8e74f2962475eeeefd5179420bd8d73a3da6c
git -C local/deps/fm1-base submodule update --init --recursive
git -C local/deps/fm1-base/bsp rev-parse HEAD
```

The BSP should report `2bd9dbe1fcbb8c67ba6721b2435f3fb0597a202a`. For a target build, install the toolchain and SDK from the pinned checkout.

```sh
(cd local/deps/fm1-base && tools/setup_toolchain.sh --only jieli,ac79-sdk)
export JIELI_TOOLCHAIN="$PWD/local/deps/fm1-base/.toolchain/jieli/toolchain"
export AC79_SDK="$PWD/local/deps/fm1-base/.toolchain/ac79-sdk"
```

fm1-base runs the Linux compiler on x86-64 Linux or through Docker or Podman. A tested native Apple silicon option uses [PI32v2 LLVM 23.1.5-5](https://github.com/jvitkauskas/pi32v2-llvm/releases/tag/pi32v2-23.1.5-5) with the [JieLi-compatible wrapper](https://github.com/jvitkauskas/pi32v2-isa/blob/main/docs/DROPIN.md). For that option set `JIELI_DOCKER=0` and point `JIELI_TOOLCHAIN` to the wrapper output. [fm1-base toolchain and SDK pins](https://github.com/charlesvestal/fm1-base/blob/2bb8e74f2962475eeeefd5179420bd8d73a3da6c/tools/toolchain.lock)

## Prepare the local Yamaha inputs

The supported 1 MiB stock ROM in CPU byte order has SHA-256 `854bad60d6168c265016d6fa94ccf616c871fef63257582daa3ee4c314ccfe84`. The modified-ROM converter and Windlist reconstruction tool also detect the corresponding word-swapped EPROM order.

For the basic C simulator, use a local VL70-m reverse-engineering tree with `vl70m_swapped.bin` at its root and the extracted `synthesis_data.bin` and `post_data.bin` under `analysis/standalone/vl_zig/`. That directory supplies data to the C renderer.

```sh
python tools/build_fm1.py local/deps/fm1-base /path/to/vl70m-research --host --no-ble
```

The basic simulator is `build/fm1/build/host/fmpm-usb_host` with Bluetooth disabled. Use the full-profile checks below for the complete panel and editor.

The **full-effects 360 MHz profile** also takes the generated files listed in the [asset manifest](../profiles/360/asset-inputs.txt). The generators in [tools](../tools) read ROM tables, captured effect and DSP state, and extracted demo events. Regenerating the full bundle requires the matching effect captures and local VL70-m research data. The ROM alone supplies the factory voice records and lookup tables. For an existing matching full-effects stock stage, copy just the manifest entries into the ignored local directory:

```sh
stock_stage=/path/to/full-effects-stock-stage
while IFS= read -r name; do
  mkdir -p "local/assets/360-stock/$(dirname "$name")"
  cp "$stock_stage/$name" "local/assets/360-stock/$name"
done < profiles/360/asset-inputs.txt
```

## Compile the full-effects 360 MHz profile

The [stock plus Windlist build](#zx0-stock-plus-windlist) is the full-effects build with all 293 presets. It uses Salvador and ZX0, as does the [browser ROM-only build](BROWSER.md). Use the command below to prepare the full-effects sources and platform. Add `--stage-only` if you only need the template for ZX0.

Without `--stage-only`, this command produces the separate 256-preset stock package at `build/vlfm1-360/app/build/fmpm.fwsc`. That package uses LZ4 and checks all preset records after repacking them into four-voice blocks.

```sh
python tools/build_360.py local/deps/fm1-base local/assets/360-stock \
  --rom local/vl70m_swapped.bin --output build/vlfm1-360 --sdk "$AC79_SDK"
```

Use a fresh output directory. The optional `--rom` input reconstructs Yamaha’s 64 factory Internal setups locally. The ZX0 packer takes the stock ROM and generates these setups automatically. Add `--stage-only` to prepare the sources or `--host` for the desktop simulator:

```sh
python tools/build_360.py local/deps/fm1-base local/assets/360-stock \
  --rom local/vl70m_swapped.bin --output build/vlfm1-host --host
mkdir -p build/vlfm1-host/check
build/vlfm1-host/app/build/host/fmpm_host fm1/panel-check.txt build/vlfm1-host/check
build/vlfm1-host/app/build/host/fmpm_host fm1/editor-check.txt build/vlfm1-host/check
```

See the [user manual](../USER_MANUAL.md#install-or-update) for the USB identity check and installer.

## Add Windlist

Save `BEST-OF.LIB` and the HTML source of Norton's program list. [Published program list and voice library](https://www.nortonmusic.com/VL70-m.html)

```sh
mkdir -p local/windlist
python tools/reconstruct_windlist.py local/vl70m_swapped.bin local/BEST-OF.LIB \
  local/VL70-m.html local/windlist/windlist.bin --manifest local/windlist/positions.json
```

### LZ4 replacement bank

Use the full-effects application stage as the template. This mode replaces all 256 presets with the reconstructed bank, including the Windlist substitutions.

```sh
python tools/convert_vl70m_rom.py local/windlist/windlist.bin \
  --template build/vlfm1-360/app --fm1-base build/vlfm1-360/platform \
  --sdk "$AC79_SDK" --output build/vlfm1-windlist
```

### ZX0 stock plus Windlist

Build a shared library from [Salvador](https://github.com/emmanuel-marty/salvador) at commit `1662b625a8dcd6f3f7e3491c88840611776533f5`. On macOS:

```sh
git clone https://github.com/emmanuel-marty/salvador.git local/deps/salvador
git -C local/deps/salvador checkout 1662b625a8dcd6f3f7e3491c88840611776533f5
salvador=local/deps/salvador/src
cc -O3 -dynamiclib -I "$salvador" -I "$salvador/libdivsufsort/include" \
  "$salvador/expand.c" "$salvador/shrink.c" "$salvador/matchfinder.c" \
  "$salvador"/libdivsufsort/lib/*.c -o local/libsalvador.dylib
```

On Linux, use `-shared -fPIC` and name the library `libsalvador.so`.

```sh
python tools/pack_zx0_presets.py local/vl70m_swapped.bin local/windlist/windlist.bin \
  local/libsalvador.dylib build/vlfm1-zx0 --template build/vlfm1-360/app
python build/vlfm1-360/platform/tools/build.py build/vlfm1-zx0/firmware --sdk "$AC79_SDK"
```

The ZX0 packer defaults to one compressed stream per voice to reduce decoding work on a cache miss. It expands the full-effects app slot to at least `0xBA000` for these streams. Persistent settings and voice storage still begin at `0xC0000`. The package adds Windlist as **BANK 3** on the panel. Use Bank Select MSB 33, LSB 4, and Program Change 0–36. The Yamaha-standard LSB 3 selects **INTERNAL** in current firmware. The generated `windlist-programs.tsv` maps those voices back to the published positions. [Cold-recall validation](VALIDATION.md#zx0-stock-plus-windlist)

The ZX0 profile queues four 256-frame blocks for live wired playback and USB capture. At 44.1 kHz, the two blocks added since the earlier ZX0 build account for about 11.6 ms of extra live latency.
