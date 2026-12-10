# Validation and known issues

The physical tests below ran at 360 MHz. Build identifiers identify the measured packages and can change when recompiling.

## Stock and Windlist LZ4

- Offline replay covered all 256 stock voices and all ten onboard and externally driven demos. The earlier physical USB regression passed both factory banks and ten onboard demos on build `52E05B1A`.
- Windlist replacement build `86231CF6` passed the physical FM-1 sweep of all 37 imported voices with zero missed refills and zero USB holds on CC2 and CC11. The test used 2.2-second held notes with varying breath and pitch bend over USB, with the speaker muted.
- Clarinet at Windlist Preset 1 program 51 is silent from A4 upward because the library's saved amplitude curve drops to zero at MIDI note 69. Blues Ha retains its CC13 pressure-model assignment.
- Effects follow the saved voice settings. Available Yamaha and MU2000 comparisons cover selected effects. Acoustic comparison against a physical VL70-m remains open.

## ZX0 stock plus Windlist

Build `0E490869` used eight voices per compressed group and stored the two stock banks and 37 Windlist voices in **178,099 bytes**. All 293 decoded records and the offline PCM matched their reference builds. All ten onboard and externally driven demos matched offline. Both controllers passed the representative strict fm1-emu cold-recall test.

The physical cold-recall sweep sent Program Change and Note On together in a single MIDI packet. Each recall changed the compressed group. All 586 trials produced USB audio with effects enabled and the speaker muted.

| Breath input | Programs tested | Missed refills | USB holds |
| --- | ---: | ---: | ---: |
| CC2 | 293 | 10 | 49 |
| CC11 | 293 | 11 | 58 |

Grunge, Ossyncro and kEWI 02 reproduced the failures on both controllers. BellMike had one intermittent hold on CC2. All 28 repeated recalls with the destination group already cached completed without misses or holds.

Build `89351DDE` packs each voice independently, skips settled smoother coefficients and uses a guarded shortcut for identical delay taps. A smaller breath-meter redraw preserves the displayed pixels. The live queue uses four blocks, adding about 11.6 ms to wired playback and USB capture compared with the earlier ZX0 build.

The FM-1 ran at 360 MHz with effects on and the speaker muted. Each trial forced a cold recall by changing voices, sent Program Change and Note On in the same USB MIDI packet, and then varied breath and pitch bend on the held note. All 586 trials confirmed the preset and produced USB audio. The 22 host captures had zero missing frames and zero timestamp gaps.

| Breath input | Programs tested | Missed refills | USB holds |
| --- | ---: | ---: | ---: |
| CC2 | 293 | 0 | 0 |
| CC11 | 293 | 0 | 0 |

All 64 repeated stress trials passed with zero missed refills and holds. All 293 preset records matched byte for byte. Offline renders of all 293 presets and all ten demos matched their references bit for bit, including both onboard and externally driven demo playback.

The packed bank uses 233,756 bytes. The application uses 718,948 of 733,116 bytes and leaves 14,168 bytes in its flash slot. Linked SRAM uses 480,984 of 495,872 bytes, with 14,888 bytes free including the 8,192-byte reserve.

## Browser-built ROM-only profile

Build `D42A0D3D` runs the ROM-only room mixer through the dual-core renderer and stages live audio in two 256-frame blocks. The browser assembled the tested image locally from the stock ROM and BEST-OF.LIB.

The physical FM-1 ran at 360 MHz with its speaker muted. Each preset played a 2.2-second held note with varying breath and pitch bend over USB MIDI. All 586 trials selected the expected preset, received all scheduled performance messages and produced USB audio. Host capture reported zero timestamp gaps and zero missing frames across 26 captures.

| Breath input | Presets tested | Missed refills | USB holds | Median of mean render times |
| --- | ---: | ---: | ---: | ---: |
| CC2 | 293 | 0 | 0 | 4.74 ms |
| CC11 | 293 | 0 | 0 | 4.75 ms |

All 293 preset renders matched the previous ROM-only build bit for bit in offline replay.

## Writable Internal bank

The full-effects ZX0 build `689A21EF` and browser-built ROM-only build `6FFDB764` include seven A/B flash pairs for Internal records. They reserve 56 KiB of persistent flash at `0xCC000–0xD9FFF`. Each slot holds 284 bytes and references its physical model. The panel simulator wrote and recalled all 64 slots across reboot, checked transfers between Custom and Internal, and preserved the preceding slot after an injected save failure. The bounce-buffer storage test also passed interrupted-write and checksum recovery cases.

| 360 MHz build | App flash used / available | SRAM used / available | Strict TRS missed refills | Peak callback |
| --- | ---: | ---: | ---: | ---: |
| Full-effects ZX0 | 722,960 / 733,116 B | 480,092 / 495,872 B | 0 | 4.722 ms |
| Browser ROM-only | 720,940 / 733,116 B | 276,212 / 495,872 B | 0 | 4.219 ms |

Strict fm1-emu played ten cold Internal recalls on CC2 and ten on CC11 per build. The trials read saved records across all seven flash groups, sent Program Change immediately followed by Note On, and applied breath and bend. The stored models were VintgLd, SimpleSy and AliBaba. The timing results cover playback. An explicit flash save can pause audio. Physical FM-1 timing remains pending.

Offline PCM was bit-identical for all 256 factory presets, 37 Windlist voices, and all ten demos tested both onboard and from external MIDI. The browser regenerated the same ROM-only package from either supported ROM byte order, with all 293 presets and ten demos. An emulated USB MIDI request returned the expected Internal voice export header and model record length.

## Yamaha Internal factory setups and native dumps

All 10,432 bytes of the 64 reconstructed payloads matched an independent instruction-level execution of Yamaha’s H8 Factory Set routine. The browser and C build tools produced identical 3,357-byte factory-bank data. The browser assembled the same package from both supported ROM byte orders and kept the 293 presets and ten demos. The factory data comes from the local ROM.

The panel simulator requested all 64 factory slots, imported all 64 changed slots and read them back byte for byte after a simulated restart. It also checked the stored note shift, a Custom model reference, malformed frames, failed flash saves and persistence. Both final packages imported a native block over the emulated USB MIDI endpoint and returned it after reboot. All 64 factory setups produced audio in the full-effects host renderer.

Strict fm1-emu at 360 MHz tested every factory Internal slot with CC2 and again with CC11. Each Program Change was followed immediately by Note On, then by changes in breath and pitch bend.

| 360 MHz build | App flash used / available | SRAM used / available | Missed refills | Peak callback |
| --- | ---: | ---: | ---: | ---: |
| Full-effects ZX0 `084CE3C2` | 727,572 / 733,116 B | 481,472 / 495,872 B | 0 of 128 recall trials | 5.148 ms |
| Browser ROM-only `A16B0C6C` | 722,316 / 733,116 B | 277,592 / 495,872 B | 0 of 128 recall trials | 4.614 ms |

All 256 stock presets, 37 Windlist voices and ten onboard and externally driven demos stayed bit-identical in offline regression tests. The effect engine takes values absent from Yamaha’s native dump from the referenced model.

### Physical FM-1, build 084CE3C2

At 360 MHz with effects enabled and the speaker muted, every Internal slot produced USB audio on a 2.2-second note with continuously varied breath and pitch bend. All eight CoreAudio captures reported zero timestamp gaps and zero missing frames.

| Controller | Slots with verified MIDI and audio | Missed refills | USB holds | Peak measured render time |
| --- | ---: | ---: | ---: | ---: |
| CC2 | 64 | 0 | 0 | 6.800 ms |
| CC11 | 64 | 0 | 0 | 6.711 ms |

All 64 native USB MIDI replies matched the ROM-derived factory dumps. Slot 64 accepted a changed name and returned the imported payload byte for byte. A bad checksum preserved the existing voice. The original Brassyn payload was restored and read back byte for byte. Acoustic comparison against a VL70-m remains unverified.

### Physical FM-1, GitHub Pages ROM-only build A16B0C6C

The live GitHub Pages package `VLFM1-ROM-Windlist-02e6ed0d.fwsc` was installed and identified as `A16B0C6C` at 360 MHz. With the speaker muted, all 64 Internal slots produced USB audio on both CC2 and CC11. Every trial used a 2.2-second note with varying breath and pitch bend.

| Controller | Slots with verified MIDI and audio | Missed refills | USB holds | USB stalls | Peak measured render time |
| --- | ---: | ---: | ---: | ---: | ---: |
| CC2 | 64 | 0 | 0 | 0 | 6.330 ms |
| CC11 | 64 | 0 | 0 | 1 | 6.346 ms |

All eight CoreAudio captures reported zero timestamp gaps and zero missing frames. The first CC11 batch, covering slots 1–16, logged one USB endpoint stall outside the per-slot measurement windows. Its hold, missed-packet and overrun counters stayed at zero.

The stall counter increments when a queued USB audio packet remains unread through the stall timeout after the stream has started flowing. The original capture omitted separate counter snapshots at open and close, so the exact phase of that event is undetermined. All 24 instrumented idle captures opened and closed with zero stalls. An exact rerun of CC11 slots 1–16 recorded zero stalls, missed refills and USB holds during capture open, playback and capture close. All 16 slots produced audio, and CoreAudio reported zero timestamp gaps and zero missing frames.

All 64 native dumps matched both the pre-flash backup and the ROM-derived factory bank. Slot 64 accepted a changed name and returned the edited payload byte for byte. A bad checksum preserved the current voice. The original Brassyn payload was restored and read back byte for byte.

## Additional limitations

- The synth is monophonic. It accepts external velocity and uses fixed audition velocity and breath for the panel keys in the standard profile.
- Bluetooth audio uses SBC in the experimental profile. Physical pairing, streaming and total playback latency still need broader hardware coverage.
- Experimental Crossfade Speed and Interpolation Speed have FM-1 measurements. A controlled VL70-m comparison remains pending.
- Guithero's relative demo loudness is logged for later investigation.
