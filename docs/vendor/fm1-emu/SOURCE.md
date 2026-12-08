# fm1-emu

The emulator is based on [fm1-emu v0.5.1 at c7e47c4](https://github.com/joakimeriksson/fm1-emu/tree/c7e47c4fcbdaafb4beffa40493da1b2b07ffa263), copyright Joakim Eriksson, [MIT license](LICENSE). The AudioWorklet is unchanged. The [packed multiply patch](packed-multiply.patch) adds the two signed halfword multiply forms used by VLFM1. No emulator firmware catalog or packages are bundled.

Apply the patch to that source tree. Run the upstream `web/build.sh` with Rust 1.98.1 and the `wasm32-unknown-unknown` target. Copy `web/dist/fm1_web.wasm` here.

SHA-256 of `fm1_web.wasm` is `3c56cc231cf9c04c24e604702f95ff76a033e8f0c6aba688f9d4121ebbb46ad7`.
