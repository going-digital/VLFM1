# Salvador

The browser ROM builder uses [Salvador commit 1662b625](https://github.com/emmanuel-marty/salvador/tree/1662b625a8dcd6f3f7e3491c88840611776533f5), the same ZX0 v2 compressor as the native build.

- Salvador is available under the [zlib license](LICENSE.zlib.md).
- Its match finder is available under [CC0](LICENSE.cc0.md).
- Its suffix-array library uses the [libdivsufsort license](LICENSE.libdivsufsort).

Build with WASI SDK 29 from the project root, with `src` pointing to the pinned Salvador checkout's `src` directory.

```sh
"$WASI_SDK/bin/clang" -O3 -DNDEBUG -mexec-model=reactor -I"$src/libdivsufsort/include" \
  -Wl,--strip-all -Wl,--export=malloc -Wl,--export=free \
  -Wl,--export=salvador_compress -Wl,--export=salvador_decompress \
  -Wl,--export=salvador_get_max_compressed_size \
  "$src"/expand.c "$src"/shrink.c "$src"/matchfinder.c \
  "$src"/libdivsufsort/lib/*.c -o docs/vendor/salvador/salvador.wasm
```
