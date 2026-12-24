# Engineering notes

## Audio and ownership

The Qt thread owns the editable project and up to 64 undo snapshots. A clip references an immutable sample buffer. Trimming and splitting change source offsets and lengths without copying audio. Waveforms use a 128-frame peak index, and the arrangement caches its static drawing until an edit, resize, zoom or scroll.

The engine has one publisher and one audio reader. The publisher copies the project description and publishes a pointer atomically. The reader marks itself active before loading that pointer. The publisher retires old snapshots on the application thread after the reader is quiescent. Keep the ordering of those operations intact. The reader never holds a shared-pointer copy that could cause last-owner destruction on the audio thread.

- `src/device.cpp` connects SDL input and output callbacks through a bounded single-producer, single-consumer queue. JACK uses one synchronous callback. The internal render block is at most 512 frames. Larger driver buffers are sliced and small buffers are supported.
- `src/engine.cpp` splits blocks at loop boundaries, mixes audio and generated voices, passes sorted note events to instruments, runs inserts, applies track gain and pan, adds the optional click and clamps the master. Invalid floating-point results are silenced at the master. The host preallocates built-in DSP scratch and avoids file access and mutexes in the callback. External plug-ins control their own processing.
- `src/project.cpp` runs the take writer on a separate thread. The audio thread enqueues dry samples in a 262,144-frame ring. The writer updates the WAV header periodically. Capture stops on a reported write failure or ring overflow. Media, exports and manifests use exclusive temporary files followed by a same-directory rename.
- `src/tuner.cpp` reduces the sample rate at the input and computes a periodicity estimate on the GUI thread. Silence or a weak periodicity match yields no note.
- `src/midi.cpp` translates note events between MIDI ticks and session frames. Repeated pitches on the same channel close the previous note. Sustain, controller data, program changes, tempo maps and SMPTE timebases are outside the current importer.
- `src/plugins.cpp`, `src/clap.cpp` and `src/vst3.cpp` implement the native adapters. The GUI probes binaries via a child process. External processors run in per-insert workers. Device changes, plug-in state capture and offline export can interrupt playback. The export path parks the callback so a plug-in instance cannot be processed concurrently by two threads.

## Performance and sample editing

- `src/live_midi.cpp` reads ALSA sequencer events on a 3 ms Qt timer. The mouse and typing keyboard use the same note handling, sustain and recording logic. The GUI enqueues events for the selected track on a bounded single-producer, single-consumer queue. The audio reader owns voice ages. A stopped transport processes the live track and its downstream routes. MIDI recording timestamps notes against the audible cursor and suspends looping.
- `src/sampler.cpp` plays immutable stereo regions with fractional-rate interpolation. A drum hit rings past note-off within its clip. A chromatic voice scales speed by pitch relative to the pad root. The step editor writes ordinary notes. Preview publishes temporary track data.
- `src/warp.cpp` uses the [Rubber Band C API](https://github.com/breakfastquay/rubberband/blob/default/rubberband/rubberband-c.h) with the R3 engine and linked channels. The offline passes study and process blocks of up to 4,096 frames. Monotone frame pairs include endpoints in the project. Omit the implicit origin in the R3 map. Check the exact output frame count before replacing a clip.
- Format 6 stores pad media and settings, rendered warp audio, warp sources and markers. Negative input numbers map to consecutive stereo pairs, beginning with −1 for 1+2. Older manifests only support the first stereo pair.

## Plug-in discovery and compatibility

`src/plugin_paths.cpp` selects the Linux module for the current CPU inside a VST3 bundle. It preserves wrapper paths, since several yabridge instances can use the same library. A manually selected Windows file must match a link to the original inside a known wrapper. The scanner ignores PE files. Only probe and worker processes adjust their environment for the private bridge. The `fretwork-windows` helper gives yabridgectl its own home and configuration directories. [Setup and usage](guide.md#windows-plug-ins) describe the optional dependencies.

`src/vst_messages.h` supplies reference-counted VST3 messages and attribute lists. Hidden parameters such as internal MIDI mappings stay out of the user controls. The processor can write to preallocated output queues. A bounded ring delivers controller updates on the worker event loop.

The `plugin_paths` test uses compiled Linux fixtures in the yabridge layout. The `windows_catalog` test substitutes local commands for Wine and yabridgectl to check paths and repeat syncs. Test real Windows plug-ins separately on a desktop with `./tools/try-vsts --windows --no-launch`. The explicit GUI test looks for a mapped X11 child with nonuniform pixels on two openings. It does not store images, test mouse gestures or evaluate the sound.

## Plug-in workers and recovery

- `src/bridge.cpp` starts `fretwork-plugin-host` next to the app. Each worker has a shared memory region of fixed size and independent audio and control pipe pairs. A byte hands off a block and the reply releases it. The synchronous round trip adds scheduling cost per insert. A 40 ms audio timeout or worker exit fails the insert. The dry input passes through on failure and export aborts. The timeout can exceed the device buffer budget. Process isolation does not restrict file access.
- `src/plugin_worker.cpp` keeps audio processing on a dedicated thread. A Qt event loop dispatches control requests and X11 editor events. Native VST2 windows use edit open, idle and close. `src/vst_frame.h` supplies the [Linux VST3 plug frame and run loop](https://github.com/steinbergmedia/vst3_pluginterfaces/blob/master/gui/iplugview.h). Editor parameter gestures reach the publisher through atomic values.
- `src/recovery.cpp` takes a project snapshot on the GUI thread, drops active processor references, and writes immutable media and the manifest in the background. A per-directory lock excludes live instances. Restoration opens the newest unclaimed snapshot in safe mode with an empty save path. A successful save or discard marks the recovered copy resolved.

## Mixer routing and timing

- The Qt thread builds a `MixGraph` in `src/routing.cpp` from channel outputs, sends and per-insert keys. A topological sort validates the complete graph, including dormant keys on bypassed and offline inserts. Buses sum main outputs and returns sum sends. Each gets stereo storage. When a channel also supplies a key, its post-fader signal replaces the input sum after consumption.
- In graph order, compute each channel's input arrival as the latest predecessor output. At each keyed insert, delay the earlier of the main and detector signals to meet the later arrival, then add the active processor's reported latency. At every summing point, including Master, delay each faster path by the difference. Bound the longest path at 480,000 frames and the sum of allocated stereo delays at 8,388,608 frames. Failing this check disables compensation with a warning in playback and rejects export.
- The publisher allocates lines and independent monitor processors. Only the reader advances their state. Ordinary fader, send level, parameter and solo edits share the prepared graph between snapshots. Solo recomputes audible routes on the reader using fixed-size bit sets. Resetting a delay invalidates its history in constant time. Plug-in restarts are handled on the application thread with the reader parked. Latency updates wait until recording ends.
- `Engine::process` keeps a source cursor and an audible cursor. At start and seek, the source advances while the latter waits for the longest path to fill. Dry capture and click follow audible time. `MixTime` maps each insert and fader to the corresponding source frame, splitting at local wraps even if the loop is shorter than the delay. Offline export runs the same graph, discards the fill and feeds silence to drain the requested end, without reading later clips. A latency change during rendering aborts the temporary file.
- With Low latency MON enabled and nonzero compensation, monitored input follows a separate path through private copies of unkeyed track built-ins and the faders along its output path. The main graph still processes playback exactly once. This leaves driver latency and the input correction setting independent of plug-in compensation.
- Format 5 adds bus and return voices, a main destination, return sends with level and tap, sidechain indices and the monitor option. Track moves and removals remap all three kinds of connection. Projects requiring none of these fields retain the minimum compatible version.

## Loop recording and take lanes

- The primary recorder and linked track writers share a start and cycle length. Each enabled track enqueues a dry stream to its own ring. Stop assembles all clips on a temporary project before publishing the group as a single edit. A zero cycle retains single-pass behavior. For loop capture, `Engine::process` wraps the transport at the exact sample boundary while the input writer advances continuously. Recording tracks suppress their own clip playback on loop passes. Monitoring, metering and the backing mix still run.
- `src/comp.cpp` maps one dry WAV into lanes. Each lane maps a half-open interval in the comp to an offset in the underlying sample. Recording correction is applied once across the stream, so partial first and last passes describe only the available frames. Recording over a matching clip uses its source offset to preserve trims.
- A swipe replaces the selected interval and merges adjacent parts using the same lane. `compSample` validates all media bounds and comp intervals, then prepares a sorted set of disjoint playback spans. At a join, a smoothstep ramp blends the two sources with complementary weights. Available overlap and half of each neighboring part limit its width. Missing coverage plays silence.
- The mixer finds the first span by binary search, reads contiguous audio directly from each lane into a shared scratch block and computes both sides only during a fade. No sample buffers are allocated in the callback. The arrangement queries source peak indexes for the waveform. Pitch processing uses `Sample::region` to materialize only the requested region on the worker thread.
- `src/comp_editor.cpp` publishes a temporary project for preview and keeps a local undo stack of lane and selection metadata. `src/take_canvas.cpp` caches waveforms separately from the cursor and swipe overlay. Apply replaces one clip, so other splits and duplicates retain the previous selection. Changing the chosen audio invalidates any previous vocal render.
- Format 3 stores shared stacks in `comps`. Each stack has a frame length, crossfade duration in milliseconds, lanes with media paths and frame ranges, and ordered `[begin, end, lane]` selections. Clips reference a stack by index. Lanes reference raw sources only. The media folder contains a single copy of each source shared between lanes. Playback spans are regenerated on load.

## Automation

- `src/automation.cpp` stores each lane as ordered frame and value pairs in a copy-on-write vector. Track volume uses dB, pan uses −1 to 1, and parameters use 0 to 1. The first and last values extend to the session edges. A disabled or empty lane returns the manual value. Linear interpolation, cubic smoothstep and hold share the same point lookup. The clock is absolute session time, independent of clip edits and tempo changes.
- The mixer evaluates track volume and pan after the inserts. Built-in effects use sample-by-sample parameter buffers only when automated. The stopped monitor path holds the values at the playhead. Recording still captures dry input. All of these paths leave manual values intact.
- External inserts use a scratch vector allocated when loading the plug-in. A changing ramp updates on a 64-frame grid anchored at frame zero and exactly at every point. A step changes at the specified frame. Only the automated insert receives smaller process calls. Each call receives its own transport position and the note events that fall inside it, with offsets relative to the call. The audio callback never creates a new parameter vector.
- `src/automation_lanes.cpp` draws the visible curves in the arrangement, sharing the ruler, zoom and snapping. One track can be expanded at a time. Editing publishes new project snapshots and records one undo step for each drag. Display updates run on the Qt thread with slider signals blocked.
- Format 4 adds optional volume and pan curves on each track and a table of parameter curves on each insert. Format 4 also accepts take stacks and vocal layers. Project loading validates shapes, strictly increasing times, value ranges and unique parameter targets. Safe mode preserves curves on offline inserts. If an automated index disappears or its saved nonempty parameter name changes, the loader keeps that insert offline and emits a warning. Plug-in versions with identical names and reordered controls can still require manual review.

## Vocal pitch

The pitch editor works on the original source audio before track inserts. The Qt thread starts one cancellable job and polls it without waiting in the audio callback. During editing, a temporary project routes the clip through the existing mixer with the current preview or the dry source. Applying replaces one clip's shared layer and adds one arrangement undo entry. Cancel restores the previous project and playhead.

- `src/crepe.cpp` runs the six convolutional layers and classifier of [CREPE Tiny](https://arxiv.org/abs/1802.06182) with Eigen. The Qt resource holds the [repacked tensors](../third_party/README.md#vocal-pitch). Initialization is lazy. Only the detector needs the model.
- `src/crepe_full.cpp` launches the optional [LibTorch](https://docs.pytorch.org/cppdocs/installing.html) worker from `optional/crepe-full/`. The DAW sends batches of up to 32 centered windows through a pipe and reads 360 pitch scores per window. The worker chooses a device at startup, reports the device in its handshake and exits when the scan ends. Cancellation kills the child. Scores must be finite and in range. The parent times out a stalled batch after 60 seconds. File paths for the worker come only from the installation or an absolute `FRETWORK_PITCH_DIR` override.
- `src/detect_voice.cpp` resamples a mono analysis signal to 16 kHz. Tiny scans 64 ms windows spaced 20 ms apart using up to six CPU workers. Full scans every 10 ms. Both refine pitch every 10 ms from local waveform periods. Confidence and periodicity checks mark unvoiced frames. Sustained changes split voiced regions into editable notes.
- `src/vocal.cpp` maps each note to a scale or manual target. A bidirectional filter smooths the requested shift within a voiced run. The renderer uses [pitch-synchronous overlap-add](https://www.fon.hum.uva.nl/praat/manual/overlap-add.html) with common stereo pulse positions and interpolation inside each grain. Shifts are limited to one octave. Bypassed notes and unvoiced frames keep their source samples.
- `src/pitch_canvas.cpp` draws the measured and requested pitch contours. `src/vocal_editor.cpp` schedules a new render after a drag ends or controls settle. It discards obsolete renders. Preview and export both use the immutable stereo buffer in `VocalLayer`. Each distinct rendered layer costs about 23 MB per minute of edited source, including layers kept alive by arrangement undo.
- Formats 2 through 6 support a shared table of edits with source offsets in samples, pitch in thousandths of a semitone and half-open note intervals in 10 ms units. Opening a project reconstructs the rendered buffers from the saved contours and dry audio. A split or duplicate shares its existing layer until edited. Basic sessions use format 1.

## Regression checks

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/tests/fretwork_benchmark
./build/tests/fretwork_benchmark --comp
./build/tests/fretwork_benchmark --comp --automation
./build/tests/fretwork_benchmark --routing
./build/tests/fretwork_benchmark --routing --isolated
./build/tests/fretwork_benchmark --routing --comp --automation
```

The desktop test uses Qt offscreen and SDL's dummy driver. It exercises playback, note editing, clip duplication, undo, simulated recording, project save and reload. It writes UI captures in the build tree. The engine suite checks channel selection, dry takes, mixing, loop boundaries, simultaneous project publication, MIDI parsing, tempo changes, tuner accuracy, resampling, safe project loading, failed export preservation and compiled gain fixtures. The probe test exercises the child process entry point. These fixtures check a controlled subset of the host contracts. Commercial compatibility requires separate testing.

The benchmark processes 4,000 timed callbacks after 200 warm-up iterations per configuration. It uses 128-frame buffers, individual stereo sample buffers and one built-in EQ per track. The `--comp` variant adds four takes per track with 16 sections and synchronized 8 ms crossfades. The `--automation` option adds three changing curves per track for volume, pan and EQ treble. The `--routing` option adds a group with keyed compression, pre/post sends to a shared room return and a 347-frame delay on one track. The `--isolated` option adds a VST3 gain fixture in a worker. Combine these options as needed. The benchmark excludes drivers, GUI drawing and commercial plug-ins. Compare distributions on the same machine with similar CPU power settings.

The `production` and `production_editor` tests exercise MIDI, sample playback, step edits, stereo warp, multitrack takes, persistence and crash recovery. The desktop test exits a separate process without cleanup and reopens its autosave. The `isolation` test drives compiled plug-ins through their editor hooks and checks worker failure, timeout, reload and export handling. It uses a test window handle and checks fallback without a display. With a working X11 display, run `FRETWORK_TEST_X11=1 ctest --test-dir build -R isolation --output-on-failure` to exercise real worker windows and editor callbacks. Check actual embedding separately with a vendor plug-in.

The `routing` test checks nested buses, key alignment, pre/post sends, solo, feedback rejection, remapping, short loops, recording, automation, dynamic latency, project reload and WAV/FLAC boundaries. It also runs compiled fixtures with a 73-frame delay and two key channels in each enabled format. CTest isolates LV2 discovery in a fixture directory. The `routing_editor` test checks preview, cancellation, undo, invalid connections and bus and return meters with dummy playback. It saves `routing.png` and `routing-mixer.png` under `build/tests/`.

The `automation` test covers point ordering, interpolation, seeks, loops, stopped monitoring, all six built-ins, instrument event offsets, invalid data and a sample comparison of live playback against a reloaded and exported session. The `engine` test also exercises automation on the compiled plug-in fixtures across different callback sizes and a safe-mode round trip. The `automation_editor` test covers point editing, lane controls, undo, track targeting, animated controls and the screenshot in `build/tests/automation.png`.

The `comping` test checks uninterrupted capture across wraps, backing playback, recording correction, incomplete takes, repeated passes, randomized swipes, crossfade continuity, arbitrary read sizes, split and trimmed clips, media reuse, invalid project data, vocal edits and WAV export. The `comp_editor` test exercises audition, swipes, draggable joins, local and arrangement undo, cancellation, import and repeated recording with SDL's dummy driver. It checks rendered lane colors and saves `build/tests/comp-editor.png`.

The `vocals` test checks a reference model output, pitch measurements on generated harmonics and vibrato, preservation of stereo phase and dry regions, cancellation, invalid edits, sample-exact session reload, trimming, splits and exported frequencies. The `vocal_editor` test exercises the offscreen dialog with mouse drags, cent adjustments, preview, note looping, split and merge, undo, redo, removal, silent input and cancellation. It captures `build/tests/vocal-editor.png`. Use actual solo singing takes to judge sound quality.

The `pitch_check` test synthesizes an A3 and verifies each installed detector. The desktop vocal test also covers a missing or broken worker, cancellation, changing detectors and restoring edits. Run CTest before and after `tools/install-crepe-full` for both configurations. A GPU test requires a CUDA build of LibTorch and visible GPU devices. Confirm the device with `./run --check-pitch`. CPU success alone cannot validate a CUDA installation.

For address and undefined behavior checks on Linux with GCC 13, use the following separate build. A small amount of optimization keeps model inference responsive under instrumentation.

```sh
cmake -S . -B build-sanitize -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_COMPILER=g++-13 \
  -DCMAKE_CXX_FLAGS_DEBUG="-O1 -g0" \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie" \
  -DCMAKE_EXE_LINKER_FLAGS="-no-pie"
cmake --build build-sanitize --parallel 4
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-sanitize --output-on-failure
```

This configuration disables leak detection. Keep release timing results separate from sanitizer runs. Apply `clang-format` to code under `src/` and `tests/`. Preserve the original files in `third_party/`.

## Packaging a release

On Ubuntu 24.04 amd64, use a clean Git checkout with the [build dependencies](../README.md#build-from-source), Git, dpkg-dev, binutils, tar and gzip. Set the application version in `CMakeLists.txt`, update the download links and add notes under `docs/releases/` before committing. Then run

```sh
./tools/package-linux
cd build-release/v0.1.0-alpha.4
sha256sum --check SHA256SUMS
apt-get --simulate install ./fretwork-0.1.0-alpha.4-ubuntu24.04-amd64.deb
```

The script builds a fresh archive of HEAD, runs CTest, stages the installation, derives Debian dependencies from the app and plug-in worker and packages both binaries and corresponding source. It refuses to overwrite a previous output directory. Test the extracted executable with `--check-pitch` and `--render-demo` before tagging the same commit.

## Optional storage-drive checkout

To create an independent working repository under `/mnt/linuxdata/Fretwork`, run `./install-linuxdata` in a terminal with write access to the drive. It clones the committed `main` history, verifies the checkout, removes the local origin reference, builds, runs tests and launches the copy. It leaves the original directory alone and stops if the destination already exists. Use `--build-only` to skip launch. Use the new checkout for subsequent work.

If the copy completed but the initial build or tests failed, run `./install-linuxdata --update` from the original checkout. It fast-forwards the destination's `main` branch, rebuilds, reruns the tests and launches the app. It stops if the destination has local commits outside the source history or uncommitted tracked changes. Use `--update --build-only` to skip launch.

## Further work

1. Validate named USB devices at multiple buffer sizes. Add automated loopback measurement, clearer dropout reporting and device recovery.
2. Test real plug-ins against the [VST3 interfaces](https://github.com/steinbergmedia/vst3_pluginterfaces) and [CLAP interfaces](https://github.com/free-audio/clap). Priorities are stable parameter identities, vendor editor compatibility, changing bus layouts and worker scheduling under load.
3. Stream long source material from disk. Add repair for interrupted takes and background media import.
4. Extend the [MIDI file](https://midi.org/standard-midi-files-specification) path with live input, controller data and tempo maps. Add automation write modes, send automation and linked comp edits for multi-microphone takes.
