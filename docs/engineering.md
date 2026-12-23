# Engineering notes

## Audio and ownership

The Qt thread owns the editable project and up to 64 undo snapshots. A clip references an immutable sample buffer. Trimming and splitting change source offsets and lengths without copying audio. Waveforms use a 128-frame peak index, and the arrangement caches its static drawing until an edit, resize, zoom or scroll.

The engine has one publisher and one audio reader. The publisher copies the project description and publishes a pointer atomically. The reader marks itself active before loading that pointer. The publisher retires old snapshots on the application thread after the reader is quiescent. Keep the ordering of those operations intact. The reader never holds a shared-pointer copy that could cause last-owner destruction on the audio thread.

- `src/device.cpp` connects SDL input and output callbacks through a bounded single-producer, single-consumer queue. JACK uses one synchronous callback. The internal render block is at most 512 frames. Larger driver buffers are sliced and small buffers are supported.
- `src/engine.cpp` splits blocks at loop boundaries, mixes audio and generated voices, passes sorted note events to instruments, runs inserts, applies track gain and pan, adds the optional click and clamps the master. Invalid floating-point results are silenced at the master. The host preallocates built-in DSP scratch and avoids file access and mutexes in the callback. External plug-ins control their own processing.
- `src/project.cpp` runs the take writer on a separate thread. The audio thread enqueues dry samples in a 262,144-frame ring. The writer updates the WAV header periodically. Capture stops on a reported write failure or ring overflow. Media, exports and manifests use exclusive temporary files followed by a same-directory rename.
- `src/tuner.cpp` reduces the sample rate at the input and computes a periodicity estimate on the GUI thread. Silence or a weak periodicity match yields no note.
- `src/midi.cpp` translates note events between MIDI ticks and session frames. Repeated pitches on the same channel close the previous note. Sustain, controller data, program changes, tempo maps and SMPTE timebases are outside the current importer.
- `src/plugins.cpp`, `src/clap.cpp` and `src/vst3.cpp` implement the native adapters. The GUI probes binaries via a child process. Trusted processors run in the host. Device changes, plug-in state capture and offline export can interrupt playback. The export path parks the callback so a plug-in instance cannot be processed concurrently by two threads.

## Regression checks

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/tests/fretwork_benchmark
```

The desktop test uses Qt offscreen and SDL's dummy driver. It exercises playback, note editing, clip duplication, undo, simulated recording, project save and reload. It writes UI captures in the build tree. The engine suite checks channel selection, dry takes, mixing, loop boundaries, simultaneous project publication, MIDI parsing, tempo changes, tuner accuracy, resampling, safe project loading, failed export preservation and compiled gain fixtures. The probe test exercises the child process entry point. These fixtures check a controlled subset of the host contracts. Commercial compatibility requires separate testing.

The benchmark processes 4,000 timed callbacks after 200 warm-up iterations per configuration. It uses 128-frame buffers, individual stereo sample buffers and one built-in EQ per track. It excludes drivers, GUI drawing and third-party plug-ins. Compare distributions on the same machine with similar CPU power settings.

For address and undefined behavior checks on Linux with GCC 13, use the following separate build.

```sh
cmake -S . -B build-sanitize -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_COMPILER=g++-13 \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie" \
  -DCMAKE_EXE_LINKER_FLAGS="-no-pie"
cmake --build build-sanitize --parallel 4
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-sanitize --output-on-failure
```

This configuration disables leak detection. Keep release timing results separate from sanitizer runs. Apply `clang-format` to code under `src/` and `tests/`. Preserve the original files in `third_party/`.

## Further work

1. Validate named USB devices at multiple buffer sizes. Add automated loopback measurement, clearer dropout reporting and device recovery.
2. Test real plug-ins against the [VST3 interfaces](https://github.com/steinbergmedia/vst3_pluginterfaces) and [CLAP interfaces](https://github.com/free-audio/clap). Priorities are stable parameter identities, native editor integration, latency compensation and process isolation.
3. Stream long source material from disk. Add recording recovery and background media import.
4. Extend the [MIDI file](https://midi.org/standard-midi-files-specification) path with live input, controller data and tempo maps. Add automation lanes, buses and take management.
