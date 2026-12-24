# Fretwork

**A general-purpose digital audio workstation for Linux.** Record audio, arrange samples, write drum and keyboard parts in the piano roll, host software instruments and mix tracks through shared effects. Fretwork runs locally in C++20 and Qt 5.

[Download alpha.4](https://github.com/RiddhiRaj/Fretwork/releases/tag/v0.1.0-alpha.4) · [User guide](docs/guide.md) · [Audio interface setup](docs/hardware.md) · [Build from source](#build-from-source) · [License](#license)

![Copper Sky in Fretwork, with a guitar input, rhythm guitar, bass, drums and keys above the insert controls](docs/session.png)

## Play your first session

**New in alpha.4** — test a VST editor before inserting a plug-in and use [compatible Windows VSTs on Linux](docs/guide.md#windows-plug-ins) with Wine and yabridge. This download also includes live MIDI, sampling, warp editing, simultaneous recording, mixer routing and autosave recovery.

On **Ubuntu 24.04 x86-64**, download the [Debian package](https://github.com/RiddhiRaj/Fretwork/releases/download/v0.1.0-alpha.4/fretwork-0.1.0-alpha.4-ubuntu24.04-amd64.deb). From the download directory, run

```sh
sudo apt install ./fretwork-0.1.0-alpha.4-ubuntu24.04-amd64.deb
fretwork
```

Press **Space** to play *Copper Sky*. All five tracks are ready, including an empty Guitar DI track for your part. The backing is generated locally. Capture starts off.

- **Bring a guitar.** Open **Audio**, choose your interface for playback and capture, select the input on Guitar DI and arm the track. Press **T** to tune, **R** to record and **Esc** to stop. Read the [monitoring guide](docs/guide.md#record-a-guitar) before enabling **MON**.
- **Start your own arrangement.** Press **Ctrl+N** for a blank session. Drop in audio files, import a MIDI file, or press **Ctrl+Shift+T** to add an instrument with a two-bar pattern.
- **Try the editors without a microphone.** The demos under **File** include audio you can edit and replay.
- **Save the song.** **Ctrl+S** saves a `.fret` project. Keep its `.fret.media/` folder beside it. **Ctrl+E** exports the arrangement or loop to 24-bit WAV or FLAC.

The [release notes](docs/releases/v0.1.0-alpha.4.md) cover checksums and the unpackaged Linux build. On other distributions, build against your system libraries.

## Play and produce

Open the **Studio** menu to record a MIDI take, load your own sounds or retime audio. [Follow the walkthrough](docs/guide.md#studio-tools).

| [Live MIDI](docs/live-midi.png) | [Drum rack](docs/steps.png) | [Stretch and warp](docs/warp.png) |
| --- | --- | --- |
| [![Live MIDI keyboard and controller mapping](docs/live-midi.png)](docs/live-midi.png) | [![Drum rack with 16 sample pads and a step grid](docs/steps.png)](docs/steps.png) | [![A timing anchor moved between two waveforms](docs/warp.png)](docs/warp.png) |
| **M** plays an instrument from an ALSA controller, mouse or computer keyboard. | **Ctrl+Shift+D** creates a rack. **B** reopens the sequencer. | **W** changes clip length in beats or seconds. Drag anchors to move individual hits. |

To record several sources together, choose an input and enable **R** on each audio track, then press **R** on the keyboard. [Check your channel mapping](docs/hardware.md#check-several-inputs-together) before a session.

## Mix a session

Choose **File → Mixer routing demo**, press **Space** and solo **Music bus**. The rhythm guitar, bass and keys share one fader. The drums still trigger the bus compressor even when you hear only the group. Open **Routing** to change the sidechain or adjust the send to **Shared room**.

[![Mixer with seven channel strips, a drum sidechain on Music bus and a shared room return](docs/routing-mixer.png)](docs/routing-mixer.png)

The engine aligns paths using the delay reported by each active plug-in. If that delay makes playing through the mix uncomfortable, turn on **Low latency MON** for the live input. [See what stays in the monitor path](docs/guide.md#delay-compensation-and-monitoring).

## Inside the editors

| [Take lanes](docs/guide.md#comp-a-guitar-solo-or-vocal) | [Vocal pitch](docs/guide.md#tune-a-vocal) | [Automation](docs/guide.md#draw-automation) |
| --- | --- | --- |
| [![Four guitar passes with a different phrase selected in each lane](docs/comp-editor.png)](docs/comp-editor.png) | [![Detected pitch and target notes in the vocal editor](docs/vocal-editor.png)](docs/vocal-editor.png) | [![Lead guitar gain, pan, overdrive and room curves](docs/automation.png)](docs/automation.png) |
| **Shift+R** records loop passes. Press **C**, drag across your favorite phrases and adjust the crossfades. | Press **V** on a solo voice. Drag a note, keep some vibrato and compare the result with the original. | Press **A** to draw volume, pan and effect changes. Use smooth ramps or stepped moves. |

The vocal editor includes **CREPE Tiny** for offline CPU pitch detection. An [optional CREPE Full worker](docs/guide.md#optional-gpu-pitch-detection) supports CPU or NVIDIA CUDA. You can reopen saved edits without the worker. The editor processes recorded clips.

## What the alpha supports

| Area | Available today |
| --- | --- |
| Tracking | Simultaneous dry float WAV recording, input meters, chromatic tuner, metronome, software monitoring and loop recording |
| Arrangement | Non-destructive trims, splits, fades, clip gain, undo, note editor, MIDI file import and export |
| Mixer | Nested buses, pre/post-fader sends, returns, sidechains, delay compensation, low-latency monitoring and automation |
| Instruments and effects | Keys, bass, drums, sample pads, chromatic sampler, overdrive, tone stack, gate, compressor, tape delay and room |
| Audio | SDL backends such as PipeWire, PulseAudio and ALSA, plus a JACK client |
| Native Linux plug-ins | VST3, CLAP, LV2, LADSPA and optional legacy VST2 with [format-specific limits](docs/guide.md#plug-ins) |
| Windows plug-ins on Linux | Experimental [Wine and yabridge integration](docs/guide.md#windows-plug-ins) for compatible Windows VST3 and VST2 plug-ins |

**Before a real session** check your [interface and timing](docs/hardware.md) and keep backups. The engine runs at 48 kHz with stereo output, one tempo, 4/4 and up to eight capture channels from one device or JACK graph. Edited audio stays in memory. Large imports and saves can pause the interface.

Each external insert runs in a separate process. Use **Editor** on compatible Linux and bridged Windows VSTs under X11 or XWayland. Only scan and load trusted binaries. A stalled plug-in can still interrupt audio. [Recovery](docs/guide.md#recover-a-session) reopens the latest unfinished autosave with third-party inserts offline. See [all current limits](docs/guide.md#limits-in-01).

## Try plug-ins

Press **Ctrl+P → Scan plug-ins** to find instruments and effects. Choose a VST and click **Test editor** to check processing and open its editor twice. Use **Insert** to keep it on the selected track. [See the plug-in browser](docs/vst-browser.png).

If you already use yabridge, open **Ctrl+P → Windows plug-ins… → Scan wrappers**. The [plug-in guide](docs/guide.md#windows-plug-ins) explains how to use a separate Wine prefix and check compatibility.

On Ubuntu 24.04 x86-64, run `./tools/try-vsts --native` from a source checkout to download and check Linux builds of [DISTRHO plug-ins](https://github.com/DISTRHO/DPF-Plugins/tree/v1.7) and [Dragonfly Reverb](https://github.com/michaelwillis/dragonfly-reverb/releases/tag/3.2.10). With Wine installed, run `./tools/try-vsts` to include yabridge and the Windows Dragonfly plug-ins. These opt-in commands run third-party code and store the pack locally.

## Build from source

On Ubuntu 24.04, install the build dependencies and run the following in a checkout or extracted source archive.

```sh
sudo apt install build-essential cmake ninja-build pkg-config qtbase5-dev libeigen3-dev \
  libsdl2-dev libsamplerate0-dev libsndfile1-dev liblilv-dev libjack-jackd2-dev \
  libasound2-dev libx11-dev librubberband-dev
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./run
```

`./run` builds the app if the executable is missing. Rebuild with `cmake --build build` after changing sources. Use `-DLEGACY_VST=OFF` to omit the VeSTige adapter or `-DBUILD_TESTING=OFF` to skip test targets. Install locally with `cmake --install build --prefix "$HOME/.local"`.

For a quick check without an interface or a display, run

```sh
./run --check-pitch
./run --render-demo copper-sky.flac
```

## Contributing

Read the [engineering notes](docs/engineering.md) for the callback design, project format, tests and benchmarks. For audio problems, [open an issue](https://github.com/RiddhiRaj/Fretwork/issues/new) with the output of `fretwork --version`, your distribution, interface model, backend, buffer size and steps to reproduce. For plug-in problems, include its name, version and format. Remove private paths and recordings from reports.

## License

Fretwork is free software under the [GNU General Public License](LICENSE), version 3 or (at your option) any later version (`GPL-3.0-or-later`). It comes without warranty. Bundled headers and model weights retain their [upstream licenses and notices](third_party/README.md).
