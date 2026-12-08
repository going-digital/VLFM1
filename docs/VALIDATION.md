# Validation and known issues

The physical tests below ran at 360 MHz. Build identifiers identify the measured packages and can change when recompiling.

## Stock and Windlist LZ4

- Offline replay covered all 256 stock voices and all ten onboard and externally driven demos. The earlier physical USB regression passed both factory banks and ten onboard demos on build `52E05B1A`.
- Windlist replacement build `86231CF6` passed the physical FM-1 sweep of all 37 imported voices with zero missed refills and zero USB holds on CC2 and CC11. The test used 2.2-second held notes with varying breath and pitch bend over USB, with the speaker muted.
- Clarinet at Windlist Preset 1 program 51 is silent from A4 upward because the library's saved amplitude curve drops to zero at MIDI note 69. Blues Ha retains its CC13 pressure-model assignment.
- Effects follow the saved voice settings. Available Yamaha and MU2000 comparisons cover selected effects. Acoustic comparison against a physical VL70-m remains open.

## ZX0 stock plus Windlist

Build `0E490869` stores the two stock banks and the 37 Windlist voices in **178,099 bytes**. All 293 decoded records and the offline PCM matched their reference builds. All ten onboard and externally driven demos matched offline. Both controllers passed the representative strict fm1-emu cold-recall test.

The physical cold-recall sweep sent Program Change and Note On together in a single MIDI packet. Each recall changed the compressed group. All 586 trials produced USB audio with effects enabled and the speaker muted.

| Breath input | Programs tested | Missed refills | USB holds |
| --- | ---: | ---: | ---: |
| CC2 | 293 | 10 | 49 |
| CC11 | 293 | 11 | 58 |

Grunge, Ossyncro and kEWI 02 reproduced the failures on both controllers. BellMike had one intermittent hold on CC2. All 28 repeated recalls with the destination group already cached completed without misses or holds. Cold recalls remain a development issue on the physical FM-1.

## Browser-built ROM-only profile

Build `D42A0D3D` runs the ROM-only room mixer through the dual-core renderer and stages live audio in two 256-frame blocks. The browser assembled the tested image locally from the stock ROM and BEST-OF.LIB.

The physical FM-1 ran at 360 MHz with its speaker muted. Each preset played a 2.2-second held note with varying breath and pitch bend over USB MIDI. All 586 trials selected the expected preset, received all scheduled performance messages and produced USB audio. Host capture reported zero timestamp gaps and zero missing frames across 26 captures.

| Breath input | Presets tested | Missed refills | USB holds | Median of mean render times |
| --- | ---: | ---: | ---: | ---: |
| CC2 | 293 | 0 | 0 | 4.74 ms |
| CC11 | 293 | 0 | 0 | 4.75 ms |

All 293 preset renders matched the previous ROM-only build bit for bit in offline replay.

## Additional limitations

- The synth is monophonic. It accepts external velocity and uses fixed audition velocity and breath for the panel keys in the standard profile.
- Bluetooth audio uses SBC in the experimental profile. Physical pairing, streaming and total playback latency still need broader hardware coverage.
- Experimental Crossfade Speed and Interpolation Speed have FM-1 measurements. A controlled VL70-m comparison remains pending.
- Guithero's relative demo loudness is logged for later investigation.
