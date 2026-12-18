# VLFM1 user manual

VLFM1 is development firmware for the M-VAVE FM-1. It plays the Yamaha VL70-m’s two banks of 128 factory voices, has 64 writable Internal slots, and can import six Yamaha Custom voices. The synth sounds one note at a time. It is designed for an external MIDI wind controller, with the onboard keys available for auditioning and playing.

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
| **GLO** | BREATH / UTIL / MIDI/WX | From HOME, opens **Wind**. Turn **SELECT** to choose MIDI channel, breath input, breath curve, or WX Lip. Turn **K1** to change it. Turn K1 clockwise for WX Expand and counterclockwise for Normal. Press **SAVE** to store the controller setup and keyboard octave. |
| **GLO** again | UTIL | Opens the global page chooser. Turn **SELECT** and press **SEL** to open a page in the [global menu](#global-menu). |
| **SAVE** | STORE | Copies a voice from HOME. Stores a draft in the editor or the system and controller setup from a global settings page. |
| **SEQ**, then **PLAY/STOP** | UTIL → DEMO | Opens the demo list, then starts or stops playback. |
| **MASTER** / **OCT− / OCT+** | POWER/VOL / FM-1 keyboard | Sets output volume or shifts onboard keys up to two octaves each way. Incoming MIDI keeps its original note numbers. |

The FM-1 uses the Yamaha's standalone voice workflow with one active voice, two factory banks, 64 Internal slots, and six Custom slots. **ARP**, **REC**, and **ALGORITHM** are unassigned. The FM-1 starts on Bank 1, Program 1 in USB device mode and reloads the saved controller setup.

### Global menu

From **HOME**, press **GLO** once for **Wind** and twice for the chooser. In the chooser, turn **SELECT** to a page and press the **SEL** button to open it. On settings pages, turn **SELECT** to move between rows and **K1** to change a value. **GLO** returns from a page to the chooser. **HOME** returns to the voice display. **SAVE** on a settings page stores the complete system and controller setup together with the panel keyboard octave.

| Page | Fields in screen order |
| --- | --- |
| **Wind** | MIDI channel, Breath in, Breath curve, WX lip |
| **USB** | **SEL** switches between USB device mode and USB MIDI host mode |
| **Bluetooth MIDI** | **SELECT** chooses a device and **SEL** connects or disconnects it |
| **Bluetooth audio** | Device, Scan, Connect, Reconnect last, Disconnect, Switch output. Available in builds with Bluetooth audio |
| **Diagnostics** | Audio load and missed refills |
| **Breath** | Mode, Velocity depth, Velocity offset, Touch EG time |
| **Touch EG** | AT low depth, AT low offset, AT high depth, AT high offset |
| **MIDI Setup** | Breath lock, WX lip lock, Receive SysEx, Device number |
| **MIDI Thru** | Output, Note filter |
| **Sound module** | Voice or VL-XG mode, XG part 1–16 or Off |
| **System tuning** | Master Tune, Transpose, MIDI volume |
| **Dump Out** | System, Current, Custom bank or Internal bank. **K1** sets the interval between blocks and **SEL** starts the USB MIDI dump |
| **Initialize** | System Initialize or Factory Set. Press **SEL** to choose the action and **SEL** again to confirm |

**Wind → MIDI channel** accepts 1–16, **All**, or **Off**. **All** merges channels into the single voice. **Off** disables playing and controlling the synth with MIDI channel messages. The panel keyboard, onboard demos and enabled Yamaha SysEx still work.

**Breath → Mode** defaults to **BC/WX** for a wind controller. **Velocity** sets the breath level from each note's velocity. In Velocity and Touch EG, CC11 is available for the voice’s expression setting. **Touch EG** starts from that velocity-derived level and moves toward a target set by MIDI channel aftertouch. Velocity depth and offset set the initial response. Touch EG time changes how quickly the envelope moves, and the four **Touch EG** settings shape its response at zero and full pressure. The standard FM-1 keys supply a fixed velocity. Use a MIDI keyboard with channel aftertouch to play the full Touch EG response.

**MIDI Setup → Breath lock** preserves the mode, breath input and curve when a sequencer sends Yamaha XG System On or Voice Mode On. **WX lip lock** independently preserves the lip mode. On a fresh setup both locks are off. An existing saved Wind setup is migrated with both locks on so its previous choices survive those messages. **Receive SysEx** and **Device number** apply to Yamaha parameter edits and Custom dumps. Device number **All** accepts every Yamaha device number. The VLFM1 browser librarian and updater use their own protocol.

**MIDI Thru → MIDI output** defaults to **Off**. **USB** forwards MIDI channel messages to the computer in USB device mode. **Bluetooth** forwards them to a connected Bluetooth MIDI device. A packet never goes back to its incoming connection. In VL-XG mode, the selected part plays locally and other channel messages can pass through. Set **Note filter** to suppress forwarded note-on and note-off on one channel, or choose **Thru** to pass those notes. The filter leaves local playing and other MIDI channel messages alone. The FM-1's TRS MIDI jack is input-only.

**Sound module → Voice** uses the receive channel set under **Wind**. **VL-XG** uses the selected part and initially listens on that part's MIDI channel. A sequencer can assign a different receive channel to the part. Supported working Part and effect settings carry over on program changes in VL-XG. Selecting an unmapped XG program silences the part until you select a mapped voice.

**System tuning → Master Tune** adjusts the tuning of the next note in tenths of a cent. **System Transpose** shifts it by up to two octaves either way. These controls apply to incoming MIDI as well as the panel keys. **MIDI Master Volume** adjusts synth level independently of the physical MASTER knob.

**Initialize → System Initialize** restores the default system and controller settings. **Factory Set** also clears saved Custom and Internal edits, reinstates the Yamaha setups on ROM-derived builds and returns to Bank 1, Program 1. Back up the saved voices from **Dump Out** before running Factory Set. Start a reset between phrases to allow the flash writes to finish.

The FM-1 receives standard MIDI from WX and breath-controller interfaces. The original Yamaha's analog breath jack and dedicated WX connector have no FM-1 counterpart. See the [VL70-m controller settings](https://mybreathmymusic.com/wp-content/uploads/2016/05/Yamaha-VL70m-manual-English.pdf#page=100) and the [VLFM1 SysEx message table](docs/MIDI.md#global-controller-setup).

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
| Internal | 33 | 3 | 0–63 for slots 1–64 |
| Bank 3 (Windlist), in ZX0 builds | 33 | 4 | 0–36 for programs 1–37 |
| VL-XG base or variation | 81 | 112–119 | Use the Yamaha VL-XG voice list. A missing variation uses the base voice if available. |
| VL-XG explicit variation | 97 | 112–119 | Use the Yamaha VL-XG voice list. The current voice stays selected if there is no mapping. |

The panel shows programs **1–128** for each original factory bank and **1–37** for **BANK 3**. For example, to select Bank 1, Program 64 (**Waterphn**), send CC0 = 33, CC32 = 0, and Program Change **63**. If your controller’s menus number programs from 1, select **64** there. A patch recall interrupts held notes and clears effect tails. Release the current note before switching voices during a performance. [Yamaha VL70-m List Book, factory banks and VL-XG voice maps](https://data.yamaha.com/files/download/other_assets/7/314687/VL70mG2.pdf)

Existing VLFM1 MIDI sequences for Windlist need CC32 changed from 3 to 4. The panel still displays **BANK 3** for Windlist, and the browser librarian keeps its existing bank IDs. [Yamaha native bank numbers](https://mybreathmymusic.com/wp-content/uploads/2016/05/Yamaha-VL70m-listbook.pdf#page=11)

## Copy and edit Internal or Custom voices

1. Choose a source voice, then press **SAVE** from HOME. On **COPY TO**, turn **SELECT** to choose **Custom** or **Internal**, and turn **PRESET** to choose the slot. Press **SEL** or **SAVE** to copy, and confirm again when the destination already has a voice. **HOME** cancels before copying.
2. From a selected Internal or Custom slot, use **EDIT**, **FX**, **ENV**, or **LFO** to edit the slot. In the **EDIT** or **FX** menu, turn **SELECT** to choose a group and press **SEL** to open it. Turn **SELECT** to browse fields and **K1** to change a value. **ENV** and **LFO** jump to their groups. All pages share the same draft.
3. Audition from the keys or your MIDI controller. The next phrase uses the draft once the current note has been released. Press **SAVE** between phrases to store the edited voice. A flash erase can interrupt audio during a save.
4. Press **HOME** to leave. If you have unsaved changes, use **SELECT** and **SEL** to keep editing or discard the draft. **SAVE** on that prompt stores the draft and returns to HOME.

Internal slots store the voice name, performance, controller and effect settings, plus the location of the underlying model. Builds made with the local VL70-m ROM start with Yamaha’s original 64 Internal setups, including their note shifts and vibrato settings. Any saved slot takes priority over its factory setup, including after a firmware update. Builds compiled without a local ROM use the corresponding **BANK 2** presets for unwritten slots.

Copy a preset from any bank to replace an Internal slot. Copying a Custom voice to Internal links the model to that Custom slot, so replacing the Custom slot can change the linked model. Copying Internal to Custom creates an independent copy. Use **Custom** for editing physical-model curves, per-key model tables and Expert Model parameters.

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

The individual blocks offer sends, returns, pan and cross-sends. For Chorus, Celeste and Flanger, use **LFO rate** in the **Chorus** block to set the speed. Supported EQs expose gain, frequency, mid width, and applicable assignment or connection settings.

In the full-effects build, **Variation** has these additional controls.

| Algorithm | Editable settings |
| --- | --- |
| Delay L/C/R, Delay L/R, Echo and Cross Delay | Tap times in tenths of a millisecond, feedback, high damping, filter cutoffs, insert dry/wet balance and connection. Delay L/C/R also has center level, Echo has a second-tap level, and Cross Delay has left, right and both input choices. |
| Compressor insert and system return | Attack, release, threshold and output level. The release control uses the measured MU2000 response, with codes 15–67 sharing the longest release. Native SysEx can also choose the three factory-supported ratio curves. |
| Aural Exciter insert | Drive and harmonic mix. The input and output filters use the selected setup. |
| Tremolo insert | LFO rate. Depth, phase and filtering use the selected setup. |
| Overdrive, Distortion and Amp Simulator | Drive, output level and insert dry/wet balance. The selected setup supplies the filters and amp model. Look in **Distortion** or **Variation**, depending on the slot. |

Reverb and Variation share delay memory. An edited setting that exceeds the available history bypasses that delay and uses the saved direct level. Untouched factory setups retain their captured coefficients. [Yamaha VL70-m List Book, effect parameters](https://jp.yamaha.com/files/download/other_assets/5/317955/VL70mE2.pdf#page=19)

The firmware reads Yamaha-size Custom records and earlier FM-1 records with either extension. The FM-1 Common extension is 56 bytes. A slot with String Resonator or Transition timing enabled uses one additional byte to store its model options. Importing a Yamaha Custom dump replaces the whole slot with the settings from the dump and resets the FM-1 model options.

## Import Yamaha Custom voices

With the factory setup derived from the ROM, C1–C6 start with Jurassic, Formula, Waterphn, SpcHorse, DinoPerc and Jason. You can back up all six from **GLO → Dump Out → Custom bank** or request a single slot's Common and Element blocks over USB MIDI.

1. To make a dump on a Yamaha VL70-m, connect its **MIDI OUT** to your computer’s MIDI interface and start capture in a SysEx librarian. On the Yamaha, open **UTIL → DUMPOUT → CUSTOM**, use **VALUE** to choose **ALL** or **C1–C6**, and confirm with **ENTER**. Save the capture as a raw `.syx` file. [Yamaha VL70-m owner’s manual, Dump Out](https://mybreathmymusic.com/wp-content/uploads/2016/05/Yamaha-VL70m-manual-English.pdf#page=103)
2. Connect the FM-1 to the computer and confirm **USB device** on the **USB** page. Check **MIDI Setup** for **Receive SysEx On** and a matching **Device number** or **All**. Return to **HOME** so you can see the import status.
3. Send the raw VL70-m **Custom** dump to **VL for FM-1**. Each slot needs its matching Common and Element blocks from the same Yamaha device number. Either block order works. The slot number in the dump determines where the voice is saved.
4. Wait for **Custom saved**. A complete transfer replaces the existing voice in that slot and saves automatically. Send dumps between phrases, since writing to flash can pause audio. A rejected or failed replacement leaves the previous saved voice available.
5. Use **SEL** or **SELECT** on HOME to reach **Custom**, then turn **PRESET**. Slots persist after power cycling. From a controller, use the Custom bank values in the table above.

The import accepts the VL70-m **Custom** format. The Yamaha’s **INTERNL** format has its own transfer procedure below. **CURRENT**, **SYSTEM**, and the stock FM-1’s DX7 banks use different formats. Keep the original SysEx files as your backup. The synth uses the saved pan and dry level. It resolves supported effects from their saved settings, including the editable Variations listed above. Other configurations require a matching capture. A voice saved with dry level zero plays only when an active effect can supply a wet signal. A program recall restores the settings from the imported dump.

## Transfer Yamaha Internal voices

The [GitHub Pages voice library](https://going-digital.github.io/VLFM1/#voices) can read or restore one native INTERNAL slot or all 64 over Web MIDI and save or open the same dumps as `.syx` files. See [the browser transfer instructions](docs/BROWSER.md#back-up-and-restore-yamaha-internal-slots).

1. To capture Yamaha’s native dump, use **UTIL → DUMPOUT → INTERNL** on the VL70-m. Select a slot or **ALL** and capture it as a raw `.syx` file in a MIDI librarian. Use the same underlying preset ROM or load the referenced Custom models on VLFM1 first. [Yamaha VL70-m owner’s manual, Dump Out](https://mybreathmymusic.com/wp-content/uploads/2016/05/Yamaha-VL70m-manual-English.pdf#page=103)
2. Connect the FM-1 in USB device mode. In **GLO → MIDI Setup**, enable **Receive SysEx** and set the Yamaha device number to match the file or choose **All**.
3. Send the file to the FM-1 over USB MIDI between performances. Allow at least **150 ms between messages** when sending a bank from a computer. Each valid message saves to its addressed slot. An open editor keeps ownership of its slot. Reselect a slot after transferring it to hear the new settings.
4. To read a slot, send a [Yamaha native dump request](docs/MIDI.md#internal-bulk-dumps) and save the reply in your librarian. For all 64, request slots 0–63 one at a time. Use the browser librarian’s portable voice export to include the underlying model or to save an Internal voice that references Windlist.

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
