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

## System utilities and VL-XG

The panel simulator verified all six ROM-derived Yamaha Custom voices and their native Common and Element replies, SYSTEM round trips and persistence, the 15-block CURRENT export and import, both initialization commands, and an injected failed flash write. The VL-XG checks covered selected-part editing, channel reassignment, silence on an unmapped program, and returning to Voice mode. In a VintgLd render, Master Tune at +100 cents measured +99.85 cents and System Transpose at +12 semitones measured +1200.26 cents. The native master-volume change from 127 to 63 reduced measured peak from 1380 to 345 PCM counts in that test.

In the full-effects builds, the three Compressor inserts and Thin Gtr's system return accepted attack, threshold and output-level edits. Muting the Compressor output silenced the inserts' wet paths and preserved Thin Gtr's dry path. The factory settings preserved the reference PCM. Ratios and release remain tied to the captured configurations.

Offline full-effects replay matched all 256 factory presets, 37 Windlist voices and all ten demos played both onboard and from external MIDI. The browser built an identical ROM-only package from both supported ROM byte orders, with all 293 presets and ten demos. An audit decrypted the template and found all 15 asset slots blank, totaling 482,608 zero-filled bytes before adding local data.

Replacing only the full-effects startup image with the browser reconstruction preserved all 256 factory preset renders and both playback paths for all ten demos. The reconstructed postprocessor startup matched byte for byte. The 128 mono and stereo mixer gain pairs can also be generated exactly from the ROM attenuation table at `0xC64F0`. The full browser profile still needs locally generated effect coefficients and routing data.

| 360 MHz build | App flash used / available | Linked SRAM used / available |
| --- | ---: | ---: |
| Full-effects ZX0 `52852315` | 734,544 / 741,308 B | 484,852 / 495,872 B |
| Browser ROM-only ZX0 `8CC5765C` | 728,328 / 733,116 B | 280,932 / 495,872 B |
| Stock-only LZ4 `6123226E` | 733,828 / 737,212 B | 485,308 / 495,872 B |

The full strict-emulator sweep exercised 293 factory and Windlist presets plus 64 Internal slots on each breath controller. It reported zero missed refills in 714 cold recalls per profile. These sweeps used the preceding full-effects `EFFAEF7C` and ROM-only `8A711A0D` / `CC9A9EFE` builds. The ROM-only `CC9A9EFE` application differed from `8A711A0D` only at three build identifier words. On the full-effects `D44A9DC0` build, the emulated USB audio captures of Jazz Sax and Eastern also recorded zero missed refills and zero USB underruns. The callback code for these runs is shared with the builds in the table.

The final ZX0 packages retested seven stock voices, including AliBaba, SimpleSy and VintgLd, and five Internal slots on each breath controller. Strict fm1-emu reported zero missed refills in 24 cold recalls per package. The full-effects package also passed the four Compressor routes with edited settings and zero misses on both breath controllers. Both final packages passed SYSTEM import and SYSTEM, CUSTOM and CURRENT readback over emulated USB MIDI.

### Physical FM-1, full-effects ZX0 build 52852315

The FM-1 rebooted into `52852315` after installation over USB MIDI from `A16B0C6C`. All six Custom voices and all 64 Internal setups matched their pre-flash backups. One Custom voice and one Internal setup accepted a temporary import and were restored byte for byte. The FM-1 also passed native and XG SYSTEM import and readback, rejected a bad SYSTEM checksum, and round-tripped all 15 CURRENT blocks. Panel Dump Out matched direct USB MIDI requests byte for byte for SYSTEM, CURRENT, the six-slot CUSTOM bank and the 64-slot INTERNAL bank.

USB audio confirmed that VL-XG played Squeeze on the reassigned MIDI channel 7, retained a 12-semitone working shift on recall, silenced an unmapped program and a disabled part, and resumed playback on a mapped program. Voice mode also resumed playback on its original channel. The capture had zero missed refills, holds, stalls and CoreAudio timestamp gaps.

Muted USB timing ran at 360 MHz with effects enabled. Each controller played 19 stock presets, one Windlist voice and six Internal setups, including AliBaba, SimpleSy, VintgLd and Ossyncro. Each trial used a 2.2-second held note with 80 scheduled breath and bend updates.

| Breath input | Presets with audio | Idle missed refills / USB holds | Sustained missed refills / USB holds | Peak measured render time |
| --- | ---: | ---: | ---: | ---: |
| CC2 | 26 | 0 / 0 | 0 / 0 | 6.784 ms |
| CC11 | 26 | 0 / 0 | 0 / 0 | 6.825 ms |

All six timing captures had zero USB stalls, missing frames and timestamp gaps. The initial CC2 pass exposed a CoreAudio queue-reset race and a host test setup that zeroed CC11 expression. The recorded results are from the corrected rerun on the same firmware. A cross-device SysEx test with a physical VL70-m remains pending.

## Parameter-driven factory effects

The full-effects build derives Delay L/C/R, Delay L/R, Echo and Cross Delay configuration from saved tap times, feedback, damping, filters, mixing and routing. The coefficient test covers 195 factory Variation records and 423 edited delay settings against Yamaha's H8 register uploads. In the panel simulator, the early stereo taps were audible in VintgLd, Waterphn, Eastern and SimpleSy with the 40/85 ms settings, and absent during the same window with the 190/230 ms settings.

The Compressor uses measured MU2000 release coefficients and supports editing among the three captured ratio curves over SysEx. Aural Exciter supports edited drive and harmonic mix, and Tremolo supports all 128 saved rate codes. Overdrive, Distortion and Amp Simulator derive drive and output gain using the sampled MU2000 gain words. Their edited inserts also honor the saved dry/wet balance. Filter and cabinet settings for these inserts still need a matching setup.

Panel simulator tests copied factory voices to Custom, edited a delay time, Compressor release, Exciter drive, Tremolo rate, Overdrive drive and Amp Simulator drive, then verified the saved values after reboot.

Offline replay of `8F03EFE3` matched `52852315` for all 256 factory presets in the wind and CC2/CC11 WX Expand fixtures, all 37 Windlist voices, and all ten demos played onboard and from external MIDI. Strict fm1-emu at 360 MHz completed 24 cold factory and Internal recalls across CC2 and CC11 with zero missed refills. The longest emulated callback was 5.103 ms.

The application uses 739,804 of 741,308 flash bytes, leaving 1,504 bytes. It uses 484,916 of 495,872 bytes of linked SRAM, leaving 10,956 bytes, including the 8,192-byte platform reserve.

### Physical FM-1, build 8F03EFE3

The FM-1 ran at 360 MHz with effects enabled and the speaker DMA muted. Each controller played all 256 stock presets with a 0.88-second breath-and-bend phrase. The sustained test held each note for 2.2 seconds and covered 12 demanding stock presets and 34 edited setups. The edited trials read back the parameters over native Yamaha SysEx before playing each note. Every trial received its scheduled MIDI messages and produced USB audio.

| Controller | Stock bank | Sustained stock / edited | Missed refills | USB holds | Peak render |
| --- | ---: | ---: | ---: | ---: | ---: |
| CC2 | 256 | 12 / 34 | 0 | 0 | 6.995 ms |
| CC11 | 256 | 12 / 34 | 0 | 0 | 7.015 ms |

The 32 CoreAudio captures, including both idle captures, had zero USB stalls, timestamp gaps and missing frames. Tests restored the pre-test system settings and master-volume control and left the speaker muted.

## Larger-text interface

The full-effects ZX0 build `5A6D39DD` uses larger text on the HOME screen, menus and editor. Offline replay matched `8F03EFE3` for all 256 factory presets and all ten onboard and externally driven demos. Strict fm1-emu at 360 MHz completed 24 cold factory and Internal recalls over CC2 and CC11 with zero missed refills and a peak callback of 5.137 ms.

The full-effects application occupies 736,704 of 741,308 flash bytes and uses 484,916 of 495,872 bytes of linked SRAM. A physical FM-1 rebooted successfully into `5A6D39DD` at 360 MHz with the speaker enabled. The native System, six Custom and 64 Internal slot dumps matched the pre-install backups byte for byte. The full physical audio timing sweep above remains the measurement of `8F03EFE3`.

The browser ROM-only build `CC01EEDC` includes the updated interface, all 293 presets, 64 factory Internal setups and all ten demos. Both supported ROM byte orders produce the same package SHA-256, `09a6040db82a5c4f88d7812750e2f9d9752372af33da7c390f0303bb97df876c`. Its 24 strict cold recalls at 360 MHz had zero missed refills and a peak callback of 4.797 ms. All 15 scaffold asset slots were checked for zero contents. The full-effects browser option also reproduces the original `5A6D39DD` package byte for byte from the matching local inputs, and verifies all 293 decoded records if the bank is edited within the available space.

## Additional limitations

- The synth is monophonic. It accepts external velocity and uses fixed audition velocity and breath for the panel keys in the standard profile.
- Bluetooth audio uses SBC in the experimental profile. Physical pairing, streaming and total playback latency still need broader hardware coverage.
- Experimental Crossfade Speed and Interpolation Speed have FM-1 measurements. A controlled VL70-m comparison remains pending.
- The ROM-only browser profile uses reconstructed startup and a lightweight room reverb. Reproducing the full-effects build from ROM and BEST-OF.LIB alone still needs a replacement for the captured effects data.
- Parameter-driven edits still need coverage for Reverb, the remaining modulation controls, Pitch Change, Early Reflections, gate effects and Touch Wah. A delay that exceeds the shared history uses the saved direct level. Missing VL70-m algorithms include Auto Pan, Auto Wah, Noise Gate and Karaoke. The remaining Reverb variants still need verification. VL-XG supports a single assigned part and a subset of the native parameter matrix.
- Guithero's relative demo loudness is logged for later investigation.
