# Fretwork user guide

[Record](#record-a-guitar) · [Mix](#route-a-mix) · [Monitor](#delay-compensation-and-monitoring) · [Comp](#comp-a-guitar-solo-or-vocal) · [Tune](#tune-a-vocal) · [Automate](#draw-automation) · [Shortcuts](#editing) · [Projects](#projects-and-storage) · [Plug-ins](#plug-ins)

## Run

Commands below assume a source checkout. For the installed app, replace `./run` with `fretwork`.

```sh
./run
```

**Space** plays the included *Copper Sky* demo. **Ctrl+N** opens a blank session. The demo generates its own backing parts locally. Capture starts disabled. The `run` script builds a release binary if one is missing.

| Command | Result |
| --- | --- |
| `./run --blank` | Start with one empty audio track |
| `./run --version` | Print the application version |
| `./run --devices` | List named devices exposed by the installed SDL audio drivers |
| `./run --check-pitch` | Analyze a 220 Hz test tone with each installed detector and print the actual CPU or GPU backend |
| `./run song.fret` | Open a project |
| `./run --render-demo demo.flac` | Render the demo without a display or audio device |
| `./run --render song.fret mix.wav` | Render a built-in-only session, without a tail, to a new file |

The command-line renderer refuses to replace existing output files or load external plug-ins. Use the desktop exporter for sessions with trusted external plug-ins.

## Record a guitar

1. Connect the interface. Select its instrument or Hi-Z mode for a direct electric guitar if available. Start with low headphone volume.
2. Open **Audio**. Select the same interface for playback and capture, enable the required number of input channels, and start at 256 frames. Try 128 if the signal is stable. JACK uses the server's buffer size and requires a 48 kHz graph.
3. Choose **Mono · Input 1** or the actual socket on the selected audio track. Arm it with the track's **R** button. Play a few loud chords and leave headroom on the meter. Press **T** for the chromatic tuner.
4. For direct monitoring, keep **MON** off. To hear the insert chain through headphones, switch off any direct monitor mix and enable **MON**. Avoid feeding an open microphone through nearby speakers.
5. Place the playhead on the ruler and press **R** to record. Press **R** again or **Esc** to finish. Capture writes a dry, 32-bit float stereo WAV. A mono input is copied to both channels. **R** suspends looping and overlapping clips play together. Use **Shift+R** to record alternate passes into take lanes.
6. Add overdrive, a tone stack, noise gate, compressor, tape delay or room effect. Drag a knob vertically. Double-click to reset it. Right-click an insert's panel to reorder it.
7. **Ctrl+S** saves a project. **Ctrl+E** exports a 24-bit WAV or FLAC. Select the arrangement or loop and an optional effect tail. The tail lets delay, reverb and instrument releases continue without bringing in later clips. The metronome and live input are excluded.

Fretwork uses the audio devices that Linux exposes. USB compatibility depends on the interface, its Linux support and its routing. The audio panel supports system defaults, SDL's available PipeWire, PulseAudio and ALSA backends, and a separate JACK client. The JACK client registers ports and attempts to connect to physical ports. Check the graph connections if a signal is missing. See the [interface check](hardware.md) before relying on it for a session.

## Route a mix

Start with **File → Mixer routing demo** in alpha.2. Press **Space**, then open **Routing** on **Music bus**. The drums drive a compressor on the other instruments. Switch the compressor's sidechain to **Off** to compare it with compression driven by the group itself. Adjust the **Shared room** send and listen to the change in ambience.

![The Music bus sends to Shared room after its fader and uses Studio kit as the compressor key](routing.png)

For your own session, open **Mixer** below the arrangement. Click a channel's output button, or select a track and press **Ctrl+Shift+M**. Changes preview during playback. **Apply routing** groups them into one undo step. **Cancel** restores the previous mix.

1. **Group tracks.** Create a **+ Bus**. Set each source track's **Output** to that bus. Their signals now share a fader and insert chain on the way to Master. You can route one bus into another.
2. **Share effects.** Create a **+ Return**, which starts with a Room insert. On each source, enable that return under **Sends** and set its level. The main output stays connected. **Post** follows the fader and pan. **Pre** takes the signal after inserts, before fader and pan. Mute closes both. The number beside the output shows how many sends are connected.
3. **Set the wet level.** On a return, the built-in Room and Tape delay produce only the effect signal. Their Mix control scales that signal. Set third-party reverbs and delays to fully wet yourself. An empty return or a bypassed effect can add another copy of the dry signal.
4. **Set up ducking.** Insert Compressor on the track or bus to turn down. In its **Sidechains** section, choose the trigger track, such as a kick. The detector receives a post-fader copy of that track. Adjust the compressor threshold and ratio while listening. Noise gate and [compatible external inserts](#plug-ins) also accept a key.

Solo a bus or return to hear what feeds it. Solo a source to hear its downstream mix. A sidechain source can keep driving a soloed processor without its own output becoming audible. Mute the source to silence the key. The editor rejects feedback, including a return feeding a bus that sends back to it. Moving a track moves its connections. Removing a destination drops its sends or keys and reroutes affected main outputs to Master.

### Delay compensation and monitoring

**PDC** displays the longest compensated path in samples. Hover for milliseconds. Zero is normal with the built-in effects in the demo. Fretwork uses the latency reported by active plug-ins to align the paths meeting at each insert, bus, return and the master. A musical echo or reverb decay stays in the mix. Start, seek and changes to the routing or reported latency can briefly hold the playhead as the delays fill. Export removes that initial delay and includes the last samples of the selected range.

- For software monitoring, enable **MON** on the input track. By default you hear the whole mix path, including its delay.
- If PDC is above zero, enable **Low latency MON** before recording. Only the live input takes the shorter path. It keeps unkeyed built-in track effects, track and parent faders, pan, mute and solo. It skips external inserts, keyed effects, bus processing and sends. With zero reported delay you still hear the full chain.
- Playback and export always use the full mix. Recording starts with the audible transport and stores dry audio. Plug-in timing changes wait until the take stops. Interface, driver and buffer delay still apply. Use the [hardware guide](hardware.md) to check recording alignment.

Compensation depends on accurate plug-in reports. If a chain exceeds 10 seconds or alignment buffers exceed 64 MiB, playback shows a PDC warning and runs without compensation. Export stops in that case or if a processor changes latency during rendering. Bypass the affected processor or use a fixed latency setting before exporting again.

## Comp a guitar solo or vocal

Try **File → Take lanes demo**. It opens four synthesized lead guitar takes over the *Copper Sky* backing track. Press **Space** to hear the comp, the performance assembled from the highlighted phrases. Try dragging across a different take for the last bar.

![Four guitar takes with selected phrases in color and draggable joins in the comp](comp-editor.png)

1. On an audio track, **Shift-drag the ruler** over the section to repeat. Press **Shift+R** to start at the loop's left edge. Play as many passes as you like, then press **R** or **Esc**. The backing tracks keep playing during each pass. Previous clips on the recording track are silent during capture. **MON** still controls live input.
2. Press **C** on the selected clip or double-click a comp. **Listen** previews a take with the backing. **Hear comp** switches back. **Solo clip** isolates the performance. Click the waveform to seek and double-click a take name to rename it.
3. Drag across a take to use that phrase, or click **Use** for all its available audio. The top row shows the result. Drag a white join to move the cut. Choose a snap grid or hold **Alt** to ignore it. **Loop swipe** (**L**) repeats the most recent selection. Use **Ctrl+wheel** to zoom, **Shift+wheel** to pan and **F** to fit.
4. Set **Crossfade** from 0 to 100 ms. The default is 8 ms. Joins shorten automatically near another cut or the edge of a recording. Use **Ctrl+Z** and **Ctrl+Shift+Z** inside the editor. **Apply comp** commits the whole edit as one undo step. **Cancel** leaves the clip as it was.

The last complete pass plays first. An unfinished pass remains available up to the point you stopped. Recording again on the same track with the exact same clip start and length adds lanes and preserves your existing choices. Other overlapping clips still mix together. Each recording run writes one continuous WAV and has a 40-minute total limit. The shortest loop for recording is 50 ms.

For existing recordings, choose **Takes → Import as takes…** to align files at the playhead. The first file takes priority where files overlap. To add alternatives to a clip, select it, press **C** and use **Add takes…**. These files line up at the clip's left edge and cover at most its current length.

For vocals, comp first and press **V** to tune the result. If a comp edit changes a tuned performance, the button reads **Apply & clear tuning**. Reopen **V** to tune the new performance or undo the comp to recover the earlier tuning. The original recordings remain intact.

## Tune a vocal

Try **File → Vocal pitch demo** to open *Afterglow*, an eight-note synthetic vowel phrase. For your own song, record or import a dry vocal on its own audio track. Select the clip and press **V** or click **Vocal pitch**. The default detector runs locally on the CPU with the bundled [CREPE Tiny model](../third_party/README.md#vocal-pitch). You can cancel it and keep the take.

![Vocal pitch editor with the Warm lead preset and two manually moved notes](vocal-editor.png)

1. Choose a key and scale. Leave **Chromatic** on to correct to the nearest semitone. The orange curve shows the measured pitch. The pale curve shows the correction target after strength, expression and glide.
2. Press **Space** to listen. Try **Warm lead** for a slightly darker tone with most of the vibrato intact, **Gentle** for lighter correction, or **Hard tune** for flat pitch centers. **Natural** is the default.
3. Drag a note vertically to choose its pitch. Hold **Shift** for finer movement. **↑** and **↓** move by semitones, or by cents with **Shift**. Purple notes keep their manual targets when the key changes. Double-click one to return it to the scale.
4. Click inside a note to set the **Split** point. **Merge right** joins adjacent notes across a continuous voiced region. **Bypass** leaves a note dry. Right-click a note for these actions. Use **Ctrl+Z** and **Ctrl+Shift+Z** within the editor.
5. Click the ruler to seek. Use **Loop note** (**L**) to repeat a selection and **Original** (**A**) to compare with the dry take. Turn off **Solo clip** to hear the mix. Scroll to change pitch range, use **Ctrl+wheel** to zoom, **Shift+wheel** to pan or **F** to fit.
6. Click **Apply tuning** to commit one undoable clip edit. Press **V** to revisit it or **Remove tuning** to restore the take. Saving keeps the original recording and pitch edits together. Playback and export use the same corrected audio.

**Strength** controls how far each pitch moves toward the chosen note. **Expression** retains the original vibrato and bends. **Glide** smooths correction changes between notes. **Formants** shifts the vocal tone independently, with negative values for a darker sound. Keep moves small for natural vocals. Large shifts, heavy reverb, doubles and background instruments can produce audible artifacts or incorrect note boundaries.

Pitch editing works on recorded clips with one voice at a time. Live input monitoring bypasses clip pitch edits. The editor processes the selected source region and leaves newly exposed audio dry if you extend the clip later. Remove tuning and reopen the editor to analyze a wider region.

### Optional GPU pitch detection

**Tiny · CPU** is included in every build. To try the larger [CREPE Full](https://github.com/marl/crepe#model-capacity) network, choose **Detector → Full · Auto** at the bottom of the editor. The detector scans the original audio every 10 ms and reports **Full · GPU** or **Full · CPU**. The pitch shifter and tone controls are shared between detectors. Try both on a difficult phrase and compare the detected notes.

Changing the detector rescans the clip. The editor keeps the style and carries manual targets and bypasses onto overlapping voiced regions. Review new note boundaries and use **Ctrl+Z** to recover the previous scan. **Apply tuning** remembers the chosen detector for new clips. **Full · Saved** means the contour came from the project. You can still edit, play and export it on another computer with only Tiny installed.

For a new checkout, build Fretwork first. The optional installer uses Python 3.9+, CMake, Ninja and the C++ headers and libraries from [LibTorch](https://docs.pytorch.org/cppdocs/installing.html) or an existing PyTorch installation. Use a CUDA-enabled distribution for NVIDIA acceleration. The installer downloads and verifies an 89 MB checkpoint. The C++ worker loads the resulting weights only during Full analysis.

```sh
# With PyTorch installed in the active environment
./tools/install-crepe-full

# Or supply a LibTorch directory and an existing checkpoint for offline setup
./tools/install-crepe-full --torch-root /path/to/libtorch --weights /path/to/full.pth

./run --check-pitch
```

Keep the selected LibTorch installation available. If it moves, rerun the installer with the new path. Full automatically uses the CPU if CUDA is unavailable. Set `FRETWORK_PITCH_CPU=1` to force this on a GPU system. If the worker fails, the editor keeps the previous scan or uses Tiny for a new clip. A regular Fretwork build works without LibTorch, Python or GPU drivers.

To install the optional worker alongside a desktop installation, use the same prefix for both `cmake --install build --prefix "$HOME/.local"` and `cmake --install build/crepe-full --prefix "$HOME/.local"`.

## Draw automation

Open **File → Automation demo** and press **Space**. In *Copper Sky · Motion*, the lead guitar fades in, travels across the stereo field and picks up more overdrive. The yellow lane changes the room effect at the ends of phrases. Click **Read** on any lane to compare that part with the manual setting.

![Four automation lanes for lead guitar volume, pan, overdrive and room mix](automation.png)

1. Select a track and press **A** or click **Automation**. The lanes appear under that track. Click the line icon beside another track's name to switch tracks. Hiding the lanes keeps the automation playing.
2. Click in the empty **Volume** lane to draw a fade. Your first click after the start creates a point at time zero using the manual level. Use **+ Lane** for pan and insert parameters. You can also right-click a gain or pan slider, an effect knob or the selected plug-in parameter slider. Large plug-ins have a searchable parameter list.
3. Drag points in time and value. Hold **Shift** to lock the time or **Alt** to ignore the arrangement snap grid. Double-click a point to type an exact value. Right-click a point to remove it. The **×** removes the whole lane. **Ctrl+Z** undoes a drag or removal in one step.
4. Click the shape name for **Linear**, **Smooth** or **Hold**. Linear connects points with straight lines. Smooth eases into each point. Hold jumps to each new value at its point. The first and last values extend beyond the ends of the curve.
5. **Read** uses the curve and the controls follow the playhead. Click it to switch to **Off** and adjust the manual setting. Switch back to resume automation. Playback and export use the same curves.

Volume spans silence at −60 dB through +12 dB. Pan runs from −100 (left) to +100 (right). Effects use 0–100% of each exposed control's range. Curves stay at their session times when you move a clip or change tempo. Moving an insert moves its automation with it. You can draw while playing. The editor does not record live fader gestures.

## Editing

| Gesture | Action |
| --- | --- |
| Space, Esc, Home | Play or pause, stop and return, rewind |
| K, L | Toggle click or loop |
| Shift-drag ruler | Set loop range |
| R, Shift+R | Record a single take, record repeated loop passes |
| C | Edit the selected audio clip’s take lanes |
| A | Show or hide automation lanes for the selected track |
| Ctrl-wheel, Shift-wheel, F | Zoom at cursor, scroll across, fit |
| Ctrl+I | Import one or more mono or stereo files at the playhead |
| Drag clip, drag its edge | Move on its lane, trim without rewriting source audio |
| S, Ctrl+D, Delete | Split selected clip at playhead, duplicate, delete |
| V | Edit the selected audio clip’s vocal pitch |
| Right-click a clip | Gain, fades, rename, loop selection and edits |
| Right-click a track | Rename, color, reorder or remove |
| Ctrl+Z, Ctrl+Shift+Z | Undo, redo |
| Ctrl+T, Ctrl+Shift+T | Add audio or instrument track |
| P | Create a two-bar note pattern |
| Ctrl+P | Insert a processor on the selected track |
| Ctrl+Shift+M | Edit outputs, sends and sidechains for the selected track |

On instrument tracks, double-click the lane to access the piano roll. Click to add or remove notes, right-click a note for length and velocity, and scroll for other pitches. Choose keys, bass, drums, or a supported instrument plug-in. **File → Import MIDI** reads note events from Standard MIDI Files of type 0 or 1 at session tempo. **Export MIDI** writes a type 1 file with note events and the session tempo. Tempo changes scale note clips and loop marks. Audio stays at its original speed and sample position.

## Projects and storage

A session has a JSON manifest such as `song.fret` and a sibling folder `song.fret.media/` with project copies of its audio. Keep these together when copying a song. Edits reference source regions. Save writes new media before replacing the manifest. Removed media and raw takes are retained. Save often and maintain backups.

This build reads formats 1 through 5. Buses, returns, sends, sidechains or Low latency MON require format 5. Otherwise automation uses format 4, take lanes use format 3, vocal tuning alone uses format 2 and basic projects use format 1. Keep a copy before editing a session you need to open with an older build.

The default session directory is `/mnt/linuxdata/Fretwork Sessions` when the drive is writable. Otherwise the application uses `Fretwork Sessions` inside the user's Documents directory. Original recordings live in `Takes/` inside the session directory. Set `FRETWORK_SESSIONS` to change this location.

## Plug-ins

Choose **Add effect → Scan plug-ins** or **Choose file**. Each scan runs in a separate process with a timeout. Scanning still executes native code. Only scan trusted binaries. Loaded plug-ins share the application process and can crash it. When opening someone else's project, choose **No** at the external code prompt to retain those inserts as inactive placeholders.

| Format | Alpha support |
| --- | --- |
| Linux VST3 | Mono or stereo main audio, one auxiliary input in bus 2, float32 processing, note events, parameter changes, component state and reported latency |
| Linux CLAP | One main bus per direction, one auxiliary input in port 2, parameter and note events, optional state and latency extensions |
| Linux VST2 | Optional VeSTige adapter for `VSTPluginMain`, replacing processors and initial delay |
| LV2 | Lilv discovery, basic audio and control ports without required host features, designated latency port |
| LADSPA | Audio and control ports, generic controls and a latency output named `latency` |

Sidechain inputs can be mono or stereo. With the flat port layouts of VST2, LV2 and LADSPA, Fretwork treats the first two audio inputs as stereo main and inputs 3 and 4, when present, as the key. Other multichannel layouts can be incompatible. Some processors also require switching their own detector to external input.

The scanner checks user and system plug-in folders and the `VST3_PATH`, `VST_PATH`, `CLAP_PATH` and `LADSPA_PATH` variables. Lilv handles LV2 search paths. For a VST3 bundle the binary is typically under `Contents/x86_64-linux/`. The host uses generic controls. It saves exposed values in parameter order, so keep plug-in versions stable. State support is bounded to 8 MiB per insert. The project manifest is limited to 32 MiB.

## Limits in 0.1

- A fixed 48 kHz stereo engine, 4/4, one tempo, up to 96 tracks, eight input channels and one armed audio track per take. Stereo capture currently selects inputs 1 and 2.
- The session timeline spans up to 12 hours. Edited media is memory resident. Each source is limited to 115.2 million frames before and after resampling, about 40 minutes at 48 kHz. An hour of stereo float audio across clips uses about 1.38 GB of memory before overhead. Large imports and saves can pause the UI.
- No vendor editor windows, Windows DLL loader, native macOS plug-ins, live MIDI input, MIDI controller import, time stretching or crash recovery for unsaved edits. The supported plug-in layouts cover a subset of each API.
- Real USB hardware and third-party commercial plug-ins still need validation. The automated tests use controlled audio input and small compiled plug-in fixtures.
