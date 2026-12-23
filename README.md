# Fretwork

A native Linux recording and mixing workstation written in C++20 and Qt 5. The first alpha is designed around recording a dry guitar part over backing tracks, changing the sound after the take, and exporting a stereo mix.

![Fretwork running the included Copper Sky session in an offscreen desktop test](docs/session.png)

## Run

```sh
./run
```

**Space** plays the included *Copper Sky* demo. **Ctrl+N** opens a blank session. The demo generates its own backing parts locally. Capture starts disabled. The `run` script builds a release binary if one is missing.

| Command | Result |
| --- | --- |
| `./run --blank` | Start with one guitar track |
| `./run --devices` | List named devices exposed by the installed SDL audio drivers |
| `./run song.fret` | Open a project |
| `./run --render-demo demo.flac` | Render the demo without a display or audio device |
| `./run --render song.fret mix.wav` | Render a built-in-only session, without a tail, to a new file |

The command-line renderer refuses to replace existing output files or load external plug-ins. Use the desktop exporter for sessions with trusted external plug-ins.

## Record a guitar

1. Connect the interface. Select its instrument or Hi-Z mode for a direct electric guitar if available. Start with low headphone volume.
2. Open **Audio**. Select the same interface for playback and capture, enable the required number of input channels, and start at 256 frames. Try 128 if the signal is stable. JACK uses the server's buffer size and requires a 48 kHz graph.
3. Choose **Mono · Input 1** or the actual socket on the selected audio track. Arm it with the track's **R** button. Play a few loud chords and leave headroom on the meter. Press **T** for the chromatic tuner.
4. For direct monitoring, keep **MON** off. To hear the insert chain through headphones, switch off any direct monitor mix and enable **MON**. Avoid feeding an open microphone through nearby speakers.
5. Place the playhead on the ruler and press **R** to record. Press **R** again or **Esc** to finish. Capture writes a dry, 32-bit float stereo WAV. A mono input is copied to both channels. Recording suspends the loop. Overlapping clips sum, so use another track for alternate takes.
6. Add overdrive, a tone stack, noise gate, compressor, tape delay or room effect. Drag a knob vertically. Double-click to reset it. Right-click an insert's panel to reorder it.
7. **Ctrl+S** saves a project. **Ctrl+E** exports a 24-bit WAV or FLAC. Select the arrangement or loop and an optional effect tail. The metronome and live input are excluded.

Fretwork uses the audio devices that Linux exposes. USB compatibility depends on the interface, its Linux support and its routing. The audio panel supports system defaults, SDL's available PipeWire, PulseAudio and ALSA backends, and a separate JACK client. The JACK client registers ports and attempts to connect to physical ports. Check the graph connections if a signal is missing. See the [interface check](docs/hardware.md) before relying on it for a session.

## Editing

| Gesture | Action |
| --- | --- |
| Space, Esc, Home | Play or pause, stop and return, rewind |
| K, L | Toggle click or loop |
| Shift-drag ruler | Set loop range |
| Ctrl-wheel, Shift-wheel, F | Zoom at cursor, scroll across, fit |
| Ctrl+I | Import one or more mono or stereo files at the playhead |
| Drag clip, drag its edge | Move on its lane, trim without rewriting source audio |
| S, Ctrl+D, Delete | Split selected clip at playhead, duplicate, delete |
| Right-click a clip | Gain, fades, rename, loop selection and edits |
| Right-click a track | Rename, color, reorder or remove |
| Ctrl+Z, Ctrl+Shift+Z | Undo, redo |
| Ctrl+T, Ctrl+Shift+T | Add audio or instrument track |
| P | Create a two-bar note pattern |
| Ctrl+P | Insert a processor on the selected track |

On instrument tracks, double-click the lane to access the piano roll. Click to add or remove notes, right-click a note for length and velocity, and scroll for other pitches. Choose keys, bass, drums, or a supported instrument plug-in. **File → Import MIDI** reads note events from Standard MIDI Files of type 0 or 1 at session tempo. **Export MIDI** writes a type 1 file with note events and the session tempo. Tempo changes scale note clips and loop marks. Audio stays at its original speed and sample position.

## Projects and storage

A session has a JSON manifest such as `song.fret` and a sibling folder `song.fret.media/` with project copies of its audio. Keep these together when copying a song. Edits reference source regions. Save writes new media before replacing the manifest. Removed media and raw takes are retained. Save often and maintain backups.

The default session directory is `/mnt/linuxdata/Fretwork Sessions` when the drive is writable. Otherwise the application uses `Fretwork Sessions` inside the user's Documents directory. Original recordings live in `Takes/` inside the session directory. Set `FRETWORK_SESSIONS` to change this location.

To create an independent working repository under `/mnt/linuxdata/Fretwork`, run `./install-linuxdata` in a terminal with write access to the drive. It clones the committed `main` history, verifies the checkout, removes the local origin reference, builds, runs tests and launches the copy. It leaves the original directory alone and stops if the destination already exists. Use `--build-only` to skip launch. Use the new checkout for subsequent work.

If the copy completed but the initial build or tests failed, run `./install-linuxdata --update` from the original checkout. It fast-forwards the destination's `main` branch, rebuilds, reruns the tests and launches the app. It stops if the destination has local commits outside the source history or uncommitted tracked changes. Use `--update --build-only` to skip launch.

## Plug-ins

Choose **Add effect → Scan plug-ins** or **Choose file**. Each scan runs in a separate process with a timeout. Scanning still executes native code. Only scan trusted binaries. Loaded plug-ins share the application process and can crash it. When opening someone else's project, choose **No** at the external code prompt to retain those inserts as inactive placeholders.

| Format | Alpha support |
| --- | --- |
| Linux VST3 | Main mono or stereo audio, float32 processing, note events, parameter changes, component state |
| Linux CLAP | One main bus per direction, parameter and note events, optional plug-in state |
| Linux VST2 | Optional VeSTige adapter for `VSTPluginMain` and replacing processors |
| LV2 | Lilv discovery, basic audio and control ports without required host features |
| LADSPA | Audio and control ports with generic controls |

The scanner checks user and system plug-in folders and the `VST3_PATH`, `VST_PATH`, `CLAP_PATH` and `LADSPA_PATH` variables. Lilv handles LV2 search paths. For a VST3 bundle the binary is typically under `Contents/x86_64-linux/`. The host uses generic controls. It saves exposed values in parameter order, so keep plug-in versions stable. State support is bounded to 8 MiB per insert. The project manifest is limited to 32 MiB.

## Limits in 0.1

- A fixed 48 kHz stereo engine, 4/4, one tempo, up to 96 tracks, eight input channels and one armed audio track per take. Stereo capture currently selects inputs 1 and 2.
- The session timeline spans up to 12 hours. Edited media is memory resident. Each source is limited to 115.2 million frames before and after resampling, about 40 minutes at 48 kHz. An hour of stereo float audio across clips uses about 1.38 GB of memory before overhead. Large imports and saves can pause the UI.
- No vendor editor windows, Windows DLL loader, native macOS plug-ins, automatic delay compensation, sidechains, buses, automation lanes, live MIDI input, MIDI controller import, time stretching, take comping or crash recovery for unsaved edits. The supported plug-in layouts cover a subset of each API.
- Real USB hardware and third-party commercial plug-ins still need validation. The automated tests use controlled audio input and small compiled plug-in fixtures.

## Build and test

On Ubuntu 24.04 the development dependencies can be installed with the following commands. The repository includes the small third-party interface headers used for an offline build.

```sh
sudo apt install build-essential cmake ninja-build pkg-config qtbase5-dev libsdl2-dev libsamplerate0-dev libsndfile1-dev liblilv-dev libjack-jackd2-dev
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/tests/fretwork_benchmark
```

Set `-DLEGACY_VST=OFF` to omit the VeSTige adapter. Set `-DBUILD_TESTING=OFF` for an application-only build. An optional `cmake --install build --prefix "$HOME/.local"` installs the executable, desktop entry and icon. Make sure the desktop can find `fretwork` on its executable search path.

See [architecture and test coverage](docs/engineering.md) and the [dependency inventory](third_party/README.md). The project's own distribution license has not been selected. The bundled interface files retain their upstream licenses. The optional VeSTige header carries GPL-2.0-or-later terms. Review licensing before publishing a release.
