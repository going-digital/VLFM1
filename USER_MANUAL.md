# VLFM1 user manual

VLFM1 is development firmware for the M-VAVE FM-1. It plays the Yamaha VL70-m’s two banks of 128 factory voices and can import six Yamaha Custom voices. The synth sounds one note at a time. It is designed for an external MIDI wind controller, with the onboard keys available for auditioning and playing.

This guide covers the 360 MHz C firmware. The optional ZX0 build adds **BANK 3**, initialized with Windlist voices, alongside the original factory banks. See [build status](docs/VALIDATION.md) for known limitations. The FM-1 appears as **VL for FM-1** over USB MIDI. [M-VAVE FM-1 manual](https://manualf.oss-cn-hongkong.aliyuncs.com/manual/MIDI-KEYBOARD/FM-1-manual.pdf) · [Yamaha VL70-m owner’s manual](https://uk.yamaha.com/files/download/other_assets/6/314686/VL70mG1.pdf)

- [Install or update](#install-or-update)
- [Play your first note](#play-your-first-note)
- [Play the onboard demos](#play-the-onboard-demos)
- [Connect a controller](#connect-a-controller)
- [Bluetooth audio output](#bluetooth-audio-output)
- [Panel controls and settings](#panel-controls-and-settings)
- [Select voices](#select-voices)
- [Copy and edit Custom voices](#copy-and-edit-custom-voices)
- [Import Yamaha Custom voices](#import-yamaha-custom-voices)
- [MIDI performance controls](#midi-performance-controls)
- [Effects and build options](#effects-and-build-options)
- [Troubleshooting](#troubleshooting)

## Install or update

Keep a backup of any presets you want to keep from your existing firmware. Connect the FM-1 to your computer with a USB data cable. If VL for FM-1 is already installed, use computer-facing USB mode. Power cycling returns it to that mode.

Use the fm1-base installer from the checkout used to build the package. It requires Python, `mido`, and `python-rtmidi`. From the project directory, run the identity check first, then install the firmware package and follow the confirmation prompt. [fm1-base installer](https://github.com/charlesvestal/fm1-base/blob/2bb8e74f2962475eeeefd5179420bd8d73a3da6c/tools/fm1_install.py) · [Compile a local package](docs/BUILDING.md)

```sh
python3 /path/to/fm1-base/tools/fm1_install.py --info
python3 /path/to/fm1-base/tools/fm1_install.py \
  /path/to/fmpm.fwsc
```

If the identity check reports `FM1_OFFICIAL_OPEN` or `FM1_COMMUNITY_…`, restore M-VAVE’s stock `FM-1.fwsc` through M-UPGRADE, restart, and repeat the identity check. Keep the cable connected and the FM-1 powered until the updater finishes. For stock firmware and M-UPGRADE, see the [M-VAVE FM-1 product page](https://www.m-vave.com/product?id=fm-1).

## Play your first note

1. Turn **MASTER** down before connecting stereo headphones or a mixer to the **3.5 mm audio output**. You can also monitor through the built-in speaker. Raise **MASTER** gradually.
2. Press **HOME**. After power-on, the first voice is Bank 1, Program 1, **Mad Tube**. Tap an onboard key to check the audio.
3. Connect the wind controller by one of the methods below. Start with the controller transmitting on MIDI channel **1**, with breath on **CC2** and ordinary MIDI pitch bend.
4. On the FM-1, press **GLO** to open **Wind** and confirm **MIDI channel 1**, **Breath input CC 2**, **Curve +0**, and **WX lip Normal**. Press **HOME** and play. The **Breath** meter should follow your breath, and **MIDI IN** should show the active port during incoming MIDI.
5. Try a sustained note with a breath swell, then overlap two notes with one breath. Voice settings determine how breath changes the tone, how the attack responds, and how the synth articulates legato.

A previously saved setup can change the defaults in step 4. The onboard keys use their own audition breath. A held external note takes priority, so release your wind notes before auditioning a voice from the keys. The two 3.5 mm jacks serve separate audio and MIDI connections. [M-VAVE FM-1 manual, rear-panel jacks](https://manualf.oss-cn-hongkong.aliyuncs.com/manual/MIDI-KEYBOARD/FM-1-manual.pdf#page=15)

## Play the onboard demos

1. From **HOME**, press **SEQ** to open **Demo Songs**.
2. Turn **SELECT** to choose one of the ten songs. Changing the song stops any current playback.
3. Press **PLAY/STOP** to start or stop the selected song. Press **HOME** to leave the demo screen.

The songs use the FM-1 synth and its current **MASTER** level. The demo player takes over the synth while a song is running. Stopping recalls the voice you had selected, with its saved patch settings. Demo voices are temporary and leave your six Custom slots and saved wind setup intact.

## Connect a controller

| Connection | Setup |
| --- | --- |
| **Wired MIDI** | Connect the controller’s **MIDI OUT** to the FM-1’s **3.5 mm MIDI IN**. For a five-pin DIN output, use a TRS MIDI adapter wired for the FM-1. A Yamaha WX controller that uses a dedicated WX connector needs an interface that supplies power and provides MIDI OUT. |
| **Through a computer** | Connect the FM-1 over USB and leave the **USB** page showing **USB device**. In your MIDI app, route the controller or MIDI track to **VL for FM-1**. This mode also provides USB audio and receives Custom voice dumps. |
| **Direct USB MIDI** | Use a class-compliant USB MIDI 1.0 controller with a powered USB hub or powered OTG adapter. The FM-1 supplies no USB bus power. From **HOME**, press **GLO** twice, select **USB**, and press **SEL** to open it. Press **SEL** again to switch modes and wait for **USB host: MIDI connected**. Monitor through the FM-1 audio output or speaker. Press **SEL** on the **USB** page again to return to computer MIDI and USB audio. |
| **Bluetooth MIDI controller** | Make the controller discoverable. From **HOME**, press **GLO** twice. Turn **SELECT** to **Bluetooth MIDI** and press **SEL** to open it. Turn **SELECT** to choose the controller and press **SEL** to connect or disconnect. |
| **Bluetooth MIDI from a phone or computer** | Select the FM-1 from the host’s Bluetooth MIDI settings or MIDI app, then route MIDI to it. |

Direct USB host mode is a development feature. Use computer-facing USB mode for firmware updates and Custom dumps. [Felucca USB host documentation](https://github.com/hugelton/felucca-bsp/blob/2bd9dbe1fcbb8c67ba6721b2435f3fb0597a202a/docs/USB_HOST.md)

The 360 MHz firmware uses an extra 256-frame block of audio staging for wired playback and USB recording. This buffers about 5.8 ms of audio so short render delays do not interrupt playback.

## Bluetooth audio output

In a build with Bluetooth audio, press **GLO** twice from **HOME**, select **Bluetooth audio**, and press **SEL** to open it. Put the headphones or speaker into pairing mode. Turn **SELECT** to **Scan**, then press **SEL**. Choose **Choose device** and turn **K1** to pick the device. Select **Connect** and press **SEL**.

The menu also offers **Reconnect last**, **Disconnect**, and **Switch output**. Press **HOME** to return to the voice while the Bluetooth connection remains active.

The dual-core SBC renderer queues one 256-frame block, adding 5.8 ms to Bluetooth output. Real FM-1 pairing, streaming and total playback latency still need hardware verification.

## Panel controls and settings

Available buttons glow at reduced brightness. Full brightness marks the active mode, transport, or octave direction. The piano keys glow at rest and light fully when pressed.

The FM-1 follows the Yamaha's select-and-adjust workflow. Turn **SELECT** to highlight a menu item or parameter, press the **SEL** button to open or confirm, and turn **K1** to adjust the selected value. **HOME** returns to the performance display. [Yamaha VL70-m owner’s manual, front-panel controls](https://uk.yamaha.com/files/download/other_assets/6/314686/VL70mG1.pdf#page=16)

| FM-1 control | VL70-m equivalent | Screen or action |
| --- | --- | --- |
| **HOME** | PLAY / EXIT | Voice name, bank, program, breath meter, recent MIDI port and keyboard octave. Turn **SELECT** or press **SEL** to change bank. Turn **PRESET** to choose the voice. |
| **EDIT** | EDIT | Opens voice editing. Its groups are **Controllers**, **Filter & EG**, **Vibrato**, **Voice & Mixer**, **Tuning**, **Model Curves**, and **Expert Model**. |
| **ENV** / **LFO** | FIL&EG / Vibrato | Shortcuts to the **Filter & EG** and **Vibrato** pages in the voice editor. |
| **FX** | EFFECT | Opens **Reverb**, **Chorus**, **Variation**, **Distortion**, and **FX Setup** for the voice being edited. |
| **GLO** | BREATH / UTIL / MIDI/WX | From HOME, opens **Wind**. Turn **SELECT** to choose MIDI channel, breath input, breath curve, or WX Lip. Turn **K1** to change it. Turn K1 clockwise for WX Expand and counterclockwise for Normal. Press **SAVE** to store the wind settings and keyboard octave. |
| **GLO** again | UTIL | Opens the global page chooser. Turn **SELECT** and press **SEL** to open **Wind**, **USB**, **Bluetooth MIDI**, **Bluetooth audio** where available, or **Diagnostics**. From a global subpage, **GLO** returns to that chooser. |
| **SAVE** | STORE | Copies a voice from HOME. Stores a draft in the editor or the wind setup on **Wind**. |
| **SEQ**, then **PLAY/STOP** | UTIL → DEMO | Opens the demo list, then starts or stops playback. |
| **MASTER** / **OCT− / OCT+** | POWER/VOL / FM-1 keyboard | Sets output volume or shifts onboard keys up to two octaves each way. Incoming MIDI keeps its original note numbers. |

The FM-1 uses the Yamaha's standalone voice workflow with one active voice, two factory banks, and six Custom slots. **ARP**, **REC**, and **ALGORITHM** are unassigned. The FM-1 starts on Bank 1, Program 1 in USB device mode and reloads the saved wind setup.

### Breath input

| Setting | Use it when | Response |
| --- | --- | --- |
| **CC 2** | Your controller sends standard breath control on CC2. | CC2 drives breath. CC11 is available separately for voices that use MIDI expression as a volume control. |
| **CC 11** | Your controller sends breath on CC11. | CC11 drives breath on every voice. Incoming CC2 is ignored and independent expression stays full. |
| **Yamaha** | Your controller or sequence relies on each Yamaha patch’s Expression Mode. | CC2 still drives breath through the selected curve. CC11 also supplies its raw value to breath on BC-mode voices. On Volume-mode voices, CC11 controls level. |

In **Normal**, the synth uses the controller’s full 14-bit MIDI pitch bend. Try **Expand** if you use a Yamaha-style tight-lip sensor with a restricted bend range. It reshapes and smooths the incoming bend. With a conventional bend control or loose-lip setup, start in **Normal**. The patch supplies the bend range unless you override it over MIDI. [Yamaha VL70-m owner’s manual, WX Lip and Breath Settings](https://mybreathmymusic.com/wp-content/uploads/2016/05/Yamaha-VL70m-manual-English.pdf#page=101)

## Select voices

On **HOME**, select a bank with **SEL** or the **SELECT** encoder, then turn **PRESET**. You can also recall the same voice from a MIDI controller or sequencer. Send CC0, CC32, and then Program Change on the configured receive channel.

| Voice bank | CC0 (MSB) | CC32 (LSB) | Program Change sent on the wire |
| --- | ---: | ---: | --- |
| Factory Bank 1 | 33 | 0 | 0–127 |
| Factory Bank 2 | 33 | 1 | 0–127 |
| Custom | 33 | 2 | 0–5 for slots 1–6 |
| Bank 3, in the ZX0 build | 33 | 3 | 0–36 for programs 1–37 |
| VL-XG base or variation | 81 | 112–119 | Use the Yamaha VL-XG voice list. A missing variation uses the base voice if available. |
| VL-XG explicit variation | 97 | 112–119 | Use the Yamaha VL-XG voice list. The current voice stays selected if there is no mapping. |

The panel shows programs **1–128** for each original factory bank and **1–37** for **BANK 3**. For example, to select Bank 1, Program 64 (**Waterphn**), send CC0 = 33, CC32 = 0, and Program Change **63**. If your controller’s menus number programs from 1, select **64** there. A patch recall interrupts held notes and clears effect tails. Release the current note before switching voices during a performance. [Yamaha VL70-m List Book, factory banks and VL-XG voice maps](https://data.yamaha.com/files/download/other_assets/7/314687/VL70mG2.pdf)

## Copy and edit Custom voices

1. Select a voice in **BANK 1**, **BANK 2**, **BANK 3** when available, or **CUSTOM**. Press **SAVE** from HOME to copy it. **EDIT**, **FX**, **ENV**, or **LFO** on a factory voice opens the copy screen before editing. On a Custom voice, these buttons open its editor directly.
2. Turn **PRESET** to pick a Custom slot. Press **SEL** or **SAVE** to copy. An occupied slot requires a second confirmation. Press **HOME** to cancel before copying.
3. In the **EDIT** or **FX** menu, turn **SELECT** to choose a group and press **SEL** to open it. Turn **SELECT** to browse fields and **K1** to change a value. Press **EDIT** or **FX** to return to their menus or use **ENV** or **LFO** to jump directly to those groups. All pages share the same draft.
4. Audition via the piano keys or your MIDI controller. The next phrase uses the draft once the current note has been released. Press **SAVE** between phrases to store the edited voice in its Custom slot.
5. Press **HOME** to leave. If you have unsaved changes, use **SELECT** and **SEL** to keep editing or discard the draft. **SAVE** on that prompt stores the draft and returns to HOME.

### Voice and model parameters

Named choices show their numeric value in parentheses, for example **Mono (0)**, **Breath (2)** for a controller source, and **C4 (60)** for a note limit. Effect types show both Yamaha type bytes, for example **Amp Simulator (75/0)**. Levels, depths and other numeric adjustments keep their usual numeric display.

| Group | Editable settings |
| --- | --- |
| **Controllers** | Pressure, embouchure, and other controller assignments and responses. Wheel, bend, aftertouch, assignable-controller, and Common trim settings. |
| **Filter & EG** and **Vibrato** | Model bases, Yamaha Common offsets, key scaling, and vibrato destinations. |
| **Voice & Mixer** | Voice and Element names, levels, pan, transpose, bend ranges, note limits, note priority, velocity, glide, expression mode, and MIDI receive switches. Turn **K2** to select a character and **K1** to change it. **Voice name** is the eight-character name on HOME. **Element name** is the separate ten-character Yamaha model name. Pan has **Random** one step left of full left. It chooses a new position when the synth selects a note. |
| **Tuning** | Detune, per-note-class scale, and the model’s encoded key pitch and detune sensitivity. For the model key fields, choose a MIDI key with **K2** and turn **K1** to edit its value. |
| **Model Curves** | The 69 decoded model curves. Use **SELECT** to choose a curve, **K2** for its base or a numbered point, and **K1** to change that value. At a point, **K3** changes its key between the adjacent points. On a two-lane curve, **K4** changes the lane. Both lanes share the point keys. |
| **Expert Model** | Recovered physical-model settings for the driver, noise, reed, pipe, pickup, excitation, filter, five-band model EQ, and envelopes. **Noise key-on reset** restarts breath noise on a retrigger. **Driver model** choices 0–3 are Pipe with Breath Noise, String with Breath Noise, Pipe, and String. |

String models also show a **String Resonator** switch and eleven parameters. Turn the switch **On** to use the saved resonator settings, or edit a setting to turn it on automatically. The four delay fields show Yamaha's stored values (0–1023). You can also adjust input gain, decay, low-pass cutoff, coupling, phase, and wet and dry levels. The switch starts **Off** when you copy a factory voice or import a Yamaha SysEx voice. While it is off, the voice uses the established FM-1 playback path.

**Transition timing** is an experimental Custom setting in **Expert Model**. **Crossfade speed** sets how quickly the two pitch-delay lanes blend on a note change. **Interpolation speed** sets how quickly the associated synthesis coefficients respond to changes such as breath pressure. Higher values make either response slower. Editing either speed enables **Transition timing** for the slot. The display shows the saved Yamaha values, 0–96 and 0–50 respectively. Each even value and the following odd value select the same VL70-m rate. The model follows Yamaha's Editor time scale. Timing on a physical VL70-m still needs a controlled comparison.

### Effect parameters

Turn **K1** on **Type** within an effect block to load a captured setup for that block. The other blocks keep their settings. The type loads that block's captured algorithm and mixer values, and the voice keeps its part send levels. **FX Setup** loads a captured configuration across all four blocks at once. The setup number is an index in the effects catalog. The renderer derives the effects from the saved parameter values.

The individual blocks offer sends, returns, pan and cross-sends. For Chorus, Celeste and Flanger, use **LFO rate** in the **Chorus** block to set the speed. Supported EQs also expose gain, frequency, mid width, and applicable assignment or connection settings. Other algorithm parameters come from the selected capture. Supported effect combinations share the available delay memory.

The firmware reads Yamaha-size Custom records and earlier FM-1 records with either extension. The FM-1 Common extension is 56 bytes. A slot with String Resonator or Transition timing enabled uses one additional byte to store its model options. Importing a Yamaha Custom dump replaces the whole slot with the settings from the dump and resets the FM-1 model options.

## Import Yamaha Custom voices

1. To make a dump on a Yamaha VL70-m, connect its **MIDI OUT** to your computer’s MIDI interface and start capture in a SysEx librarian. On the Yamaha, open **UTIL → DUMPOUT → CUSTOM**, use **VALUE** to choose **ALL** or **C1–C6**, and confirm with **ENTER**. Save the capture as a raw `.syx` file. [Yamaha VL70-m owner’s manual, Dump Out](https://mybreathmymusic.com/wp-content/uploads/2016/05/Yamaha-VL70m-manual-English.pdf#page=103)
2. Connect the FM-1 to the computer and confirm **USB device** on the **USB** page. Return to **HOME** so you can see the import status.
3. Send the raw VL70-m **Custom** dump to **VL for FM-1**. Each slot needs its matching Common and Element blocks from the same Yamaha device number. Either block order works. The slot number in the dump determines where the voice is saved.
4. Wait for **Custom saved**. A complete transfer replaces the existing voice in that slot and saves automatically. Send dumps between phrases, since writing to flash can pause audio. A rejected or failed replacement leaves the previous saved voice available.
5. Use **SEL** or **SELECT** on HOME to reach **Custom**, then turn **PRESET**. Slots persist after power cycling. From a controller, use the Custom bank values in the table above.

The import accepts the VL70-m **Custom** format. The Yamaha’s **CURRENT**, **INTERNL**, and **SYSTEM** dumps and the stock FM-1’s DX7 banks use different formats. Keep the original SysEx files as your backup. The synth uses the saved pan and dry level. The firmware plays saved effect settings for supported profiles and allows live edits to compatible EQ settings and effect sends and returns. A voice saved with dry level zero plays only when an active effect can supply a wet signal. Unmatched effect profiles bypass the affected processor. A program recall restores the settings from the imported dump.

## MIDI performance controls

| MIDI message | Use |
| --- | --- |
| Notes and velocity | Plays the voice on one receive channel. Note On with velocity zero acts as Note Off. |
| CC2 / CC11 | Breath or expression according to **Breath input**. |
| CC1, CC4, CC13, CC16, and channel pressure | Voice-specific expression. Try CC13 on **Shakuha!** for a register change. |
| Pitch Bend | Uses the selected voice’s ranges and the panel’s WX lip mode. |
| CC5 / CC65 | Glide time and portamento switch. The voice determines how the glide behaves. |
| CC7 / CC10 | Part volume and pan. **MASTER** sets the overall output level. |
| CC64 | Hold 1 (sustain). |
| CC91 / CC93 / CC94 | Reverb, Chorus-block and Variation sends where the recalled voice's routing enables them. Variation inserts remain independent of CC94. |
| CC120 / CC121 / CC123 | All Sound Off, Reset All Controllers, and All Notes Off. Use CC120 to silence a stuck sound and clear its tail. |

To set the pitch-bend range for the current voice, send RPN **0/0** with CC101 = 0 and CC100 = 0, then send the range in semitones on CC6 (0–24). This sets both directions. A factory recall restores that voice’s bend ranges. The firmware also supports selected Yamaha RPNs and NRPNs for tuning and voice changes. Send supported Native Format SysEx edits over TRS or computer-facing USB. See the [project MIDI edit reference](docs/MIDI.md) for the supported SysEx messages and their behavior on recall.

## Effects and build options

The firmware includes stereo reverb, the Chorus block, Variation and the supported mono inserts. Drive and Amp Simulator use approximations based on Yamaha's archived software. The firmware takes the effect configuration from the selected voice. WX Lip is on the **Wind** page.

AtackSyn recalls with its stereo EQ unassigned. To audition the saved EQ as an insert, select AtackSyn in the first factory bank and send `F0 43 10 57 02 01 5B 00 F7`. CC91 and CC93 then take their signal after the EQ. Recall the voice again to restore the factory assignment. In Custom voices the stereo EQ can also run as a system effect with a CC94 send.

The candidate uses both processor cores in Normal and Expand modes. It buffers one additional 256-frame audio block, adding about 5.8 ms. The onboard keys use fixed audition velocity and breath. A separate prototype can read velocity on supported rows and use a fixed fallback on others. External MIDI velocity is available in this build.

See [build status and validation](docs/VALIDATION.md) for the playback and timing checks.

## Troubleshooting

| Symptom | What to check |
| --- | --- |
| No sound from the controller | Audition the voice from the keys. Match the controller’s transmit channel to **GLO → Wind → MIDI channel**. Check **MIDI IN** while playing, then check the breath meter. For TRS, verify the MIDI adapter wiring and the controller’s MIDI OUT connection. |
| Notes trigger but breath does nothing | Check whether the controller sends CC2 or CC11 and choose the matching **Breath input**. Start with **Curve +0**. In Yamaha mode, CC11 can behave as level only, depending on the patch. |
| Bend feels too sensitive or slow | Start with **WX lip Normal** and recall the patch to restore its bend range. Try **Expand** for a compatible tight-lip sensor. |
| The computer loses the USB MIDI port | Return **GLO → USB → SEL** to **USB device**, or power cycle and reconnect the data cable. Use **USB device** for MIDI librarian transfers. |
| A directly connected USB controller never appears | Verify **USB host: waiting**, a data-capable connection, external power, and a USB MIDI 1.0 controller. |
| Custom bank is missing or a voice is silent | Check for **Custom saved** and try one complete Custom slot. Check the file format, block pair, receive switches, key range, and saved dry level. |
| A note hangs | Send CC120 on the receive channel, then check that the controller sends Note Off. USB and Bluetooth disconnect release the notes owned by that link. Wired controllers that transmit MIDI Active Sensing can also time out after 300 ms without traffic. |
| Audio cracks up or drops out | Check whether **Underruns** increases during the phrase on **Diagnostics**. Record the patch, MIDI connection, and phrase so the timing case can be replayed. |

## Reference manuals

- [M-VAVE FM-1 user manual](https://manualf.oss-cn-hongkong.aliyuncs.com/manual/MIDI-KEYBOARD/FM-1-manual.pdf) for the physical panel, power, and connectors.
- [Yamaha VL70-m owner’s manual](https://mybreathmymusic.com/wp-content/uploads/2016/05/Yamaha-VL70m-manual-English.pdf) for wind-controller technique, original voice parameters, and bulk dumps.
- [Yamaha VL70-m List Book](https://data.yamaha.com/files/download/other_assets/7/314687/VL70mG2.pdf) for voice names, bank maps, effects, and MIDI specifications.
