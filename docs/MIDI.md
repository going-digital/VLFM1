# Yamaha SysEx controller edits

Send Native Format messages over TRS or computer-facing USB MIDI using Yamaha device number 1. The firmware applies edits in MIDI order. Program Change and panel recall use the Yamaha's VOICE-mode behavior for Common Part settings, including recalls through VL-XG bank aliases. A recall also restores the selected voice's Element settings. See [Custom bank import](../USER_MANUAL.md#import-yamaha-custom-voices) for USB bulk dumps. [Yamaha VL70-m List Book, Native Format](https://data.yamaha.com/files/download/other_assets/7/314687/VL70mG2.pdf#page=31)

For Common Part edits, use `F0 43 10 57 08 00 aa vv F7`.

| Hex address `aa` | Controller settings |
| --- | --- |
| `08` | Note shift, `40` for zero semitones, range `28–58` |
| `0C–0D` | Velocity sensitivity depth and offset, `40` for their neutral settings |
| `0F–10` | Lowest and highest accepted MIDI notes |
| `15–17` | Vibrato rate, depth and delay |
| `18–19` | Filter cutoff and resonance |
| `1A–1C` | Envelope attack, decay and release |
| `1D–21` | Modulation wheel pitch, filter, amplitude, LFO pitch and LFO filter depth |
| `23–27` | Pitch bend upper range, filter, amplitude, LFO pitch and LFO filter depth |
| `41–4C` | Scale tuning from C through B, `40` for zero cents |
| `4D–51` | Channel pressure pitch, filter, amplitude, LFO pitch and LFO filter depth |
| `59–5E` | Assignable controller number, then the five depths in the same order |
| `67–68` | Portamento switch and time, with `00` for off and `01` for on |
| `69–6C` | Pitch-envelope initial level, attack time, release level and release time |
| `70` | Pitch bend lower range |
| `71–73` | Filter envelope depth, bass and treble |

For part detune, send `F0 43 10 57 08 00 09 hh ll F7` in one frame. Each value carries one hexadecimal digit, high digit first. For example, `08 00` gives zero detune and `08 0A` gives +1 Hz. Note shift, detune and scale tuning apply when the next note is selected. Note limits apply to new external notes and leave note releases available. Moving one endpoint beyond the other moves both bounds to the edited note. [Yamaha VL70-m List Book, Common Part parameters](https://data.yamaha.com/files/download/other_assets/7/314687/VL70mG2.pdf#page=34)

For example, send `F0 43 10 57 08 00 23 4C F7` for a ±12-semitone bend range. Then send `F0 43 10 57 08 00 70 3E F7` to limit the downward direction to two semitones. An upper-range edit sets both directions, so send it first.

The vibrato, filter, envelope and tone edits use `40` as neutral, just like NRPN data entry. SysEx and NRPN write the same working offsets. Attack and release edits update a sounding note's pressure and amplitude envelopes. Decay takes effect on the next retrigger. Factory recall restores the neutral offsets. [Yamaha VL70-m List Book, Common Part parameters](https://data.yamaha.com/files/download/other_assets/7/314687/VL70mG2.pdf#page=34)

Pitch-envelope offsets also use `40` as neutral and reset on factory recall. A fresh attack takes all four offsets from the working voice. A held note, its legato transitions and its release keep the pitch envelope set up by the original attack. To raise the next attack's initial pitch-envelope level by 24 steps, send `F0 43 10 57 08 00 69 58 F7`. The patch controls how much of this envelope goes to pitch and embouchure. [Yamaha VL70-m List Book, pitch-envelope offsets](https://data.yamaha.com/files/download/other_assets/7/314687/VL70mG2.pdf#page=35)

The original H8 routine at `02C1A8` chooses pitch-envelope polarity from the peak curve. The C synth uses that rule, and the desktop build applies the same correction when staging an older reverse-engineering snapshot. Run `python3 tools/check_pitch_envelope.py "/path/to/VL70m reverse"` to compare 6,912 initializations across all 256 factory voices and 216 attack and release traces against the H8.

In the FM-1 wind-controller replay, the polarity correction changed the PCM for 24 factory voices, including SuperBas, JzTrump2 and NuAltSax. All 256 voices passed the playback checks.

For Common Misc edits, use `F0 43 10 57 09 00 aa vv F7`. Each controller pair adds a modifier to the selected voice. Source `00` disables the modifier and depth `40` is neutral. The controller pairs carry across factory recalls and Reset All Controllers. Reset All Controllers also preserves the two key scales. A factory recall resets both scale breakpoints to MIDI note 60 and both depths to neutral. [Yamaha VL70-m List Book, Common Misc parameters](https://data.yamaha.com/files/download/other_assets/7/314687/VL70mG2.pdf#page=36)

| Hex addresses `aa` | Common Misc settings |
| --- | --- |
| `03/04`, `05/06`, `07/08` | Source and depth for pressure, embouchure and tonguing, respectively |
| `09/0A`, `0B/0C`, `0D/0E` | Source and depth for scream, breath noise and growl |
| `0F/10`, `11/12`, `13/14`, `15/16` | Source and depth for throat formant, harmonic enhancer, damping and absorption |
| `17/18`, `19/1A` | Breakpoint and depth for amplitude and filter key scaling |

Send `F0 43 10 57 09 00 05 02 F7` and then `F0 43 10 57 09 00 06 60 F7` to add a CC2 embouchure modifier at depth +32. You can then switch factory patches and keep the modifier.

For Element edits, use `F0 43 10 57 20 00 aa vv F7` for sources, curves and embouchure mode. Send a depth as one two-byte value with `F0 43 10 57 20 00 aa hh ll F7`. The endpoints are `01 01` for −127 and `00 7F` for +127. Curves use signed seven-bit values from `70` through `10` (−16 through +16). [Yamaha VL70-m List Book, Element parameters](https://data.yamaha.com/files/download/other_assets/7/314687/VL70mG2.pdf#page=39)

| Element control | Source address | Depth address | Curve or mode address |
| --- | --- | --- | --- |
| Pressure | `0B` | `0C` | `0E` |
| Filter | `0F` | `10` | `12` |
| Amplitude | `13` | `14` | `16` |
| Embouchure | `17` | `18` upper, `1A` lower | `1C` mode |
| Tonguing | `1D` | `1E` | `20` |
| Scream | `21` | `22` | `24` |
| Breath noise | `25` | `26` | `28` |
| Growl | `29` | `2A` | `2C` |
| Throat formant | `2D` | `2E` | `30` |
| Harmonic enhancer | `31` | `32` | `34` |
| Damping | `35` | `36` | `38` |
| Absorption | `39` | `3A` | `3C` |

Send `F0 43 10 57 20 00 17 02 F7` to assign CC2 breath to the working voice's reed embouchure. Source `00` turns the assignment off. Values `60`, `61` and `62` use channel pressure, note velocity and pitch bend. Embouchure mode `00` uses the center as its base and `01` uses the minimum.

`tools/check_voice_edits.py` matches the H8 ROM across 7,426 Common Part, 3,072 Common Misc and 6,426 Element cases. `tools/check_patch_recall.py` checks Common Part and Common Misc edits across both banks in Yamaha VOICE and VL-XG modes. `tools/check_usb_sessions.py` verifies edit order and frame handling in the staged USB and TRS parsers.

