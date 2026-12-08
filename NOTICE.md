# Third-party notices

The VLFM1 application and build tools are published for inspection. A project-wide redistribution license has yet to be selected.

- The 360 MHz platform patch derives from [fm1-base](https://github.com/charlesvestal/fm1-base) and [felucca-bsp](https://github.com/hugelton/felucca-bsp). Keep the original file notices when applying or redistributing changes to those files. Most use MPL 2.0. The [platform patch notices](profiles/360/NOTICE.md) identify the files with other terms and link to full upstream attributions.
- The large voice-name font uses Atkinson Hyperlegible Mono under the SIL Open Font License. The embedded glyphs retain the [font notice](fm1/home_lcd_font-LICENSE.txt).
- Optional preset packing uses [Salvador](https://github.com/emmanuel-marty/salvador) as an external encoder. The browser builder runs a [WebAssembly build of Salvador](docs/vendor/salvador/SOURCE.md). [ZX0](https://github.com/einar-saukas/ZX0) was designed by Einar Saukas. The runtime implements the forward ZX0 v2 format in C.
- The FM-1 packager uses files from the JieLi AC79 SDK. Obtain them from the SDK checkout identified in the [build instructions](docs/BUILDING.md).
- The browser tools use [fm1-emu under MIT](docs/vendor/fm1-emu/SOURCE.md) and the [fm1-base Web MIDI updater under MPL 2.0](docs/vendor/fm1-base/SOURCE.md). The standalone [VL model panel](docs/vendor/vl-model/SOURCE.md) uses GPL-3.0 code from urtzurd’s PLG150-VL Web Editor.
- The browser's ROM-only firmware scaffold has empty asset slots. Its application source, platform dependencies and bundled component licenses are listed with the [scaffold build instructions](docs/rom-only/SOURCE.md).
- Yamaha ROM contents, demo scores, generated lookup data, and Norton Music's Best of the Windlist library are separate local inputs. Keep them under their applicable terms.

Yamaha, VL70-m, M-VAVE, and FM-1 are used to identify compatible instruments and hardware.
