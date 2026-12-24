# First interface check

Use a disposable session until you have confirmed the device, channel routing and timing. Capture defaults to off each time the program starts. Fretwork does not install drivers, change system audio profiles or start a JACK server.

## Check visibility

Connect the interface before opening Audio setup. With an installed package, substitute `fretwork` for `./run` below. Run these commands from the desktop session that owns the audio devices.

```sh
./run --devices
arecord -l
aplay -l
```

The first command reports device names returned by SDL. The other two commands, provided by alsa-utils, report what ALSA sees for recording and playback. Graph ports can differ from hardware channel numbers. A stereo desktop profile may expose only two inputs on a larger interface.

If an interface is missing, check the desktop sound profile and the active audio service. For JACK, inspect the graph and connect the desired source ports to Fretwork's input ports. When using PipeWire's JACK compatibility library with the wrapper installed, try `pw-jack ./run` and select JACK in Audio. The [PipeWire wrapper documentation](https://docs.pipewire.org/page_man_pw-jack_1.html) describes how this chooses the client library.

## Check a take

1. Start with an empty session and select your interface for both directions. Set 48 kHz on the device or JACK server. On SDL backends try a buffer of 256 frames first. Enable the input channels you need.
2. Choose the mono input your guitar is connected to. Arm the lane and keep software monitoring off. Confirm the lane meter follows the instrument. It measures the dry level while armed. The status bar reports the strongest enabled input.
3. Record 20 seconds. Stop, disarm, rewind and listen. Check left and right playback and the drop counter. Check the raw file in the session directory's Takes folder. The click and inserts should be absent from the raw file.
4. With headphones connected and direct monitoring off, enable MON. Check that an insert affects the monitored sound and the mix. Switch MON off again before changing devices.
5. Try a two-minute overdub against the click. Check for drift at the start and end. Test a lower buffer only if stable. A block of 128 frames at 48 kHz spans 2.67 ms. Actual monitoring latency also includes capture, playback, hardware and any extra buffering.
6. For repeatable overdub timing, use the interface's own loopback facility if available. Compare the recorded transient with the source. A steady delay of 240 samples corresponds to 5 ms at 48 kHz. Enter 240 in **Shift takes earlier** to advance subsequent takes by that amount. Keep monitoring disabled during the loopback check. This offset changes clip placement and preserves the untrimmed WAV.
7. Save, close, reopen, and export a short loop. Verify the file with a separate player. Keep the manifest, media folder and original takes until you have a verified backup.

## Check several inputs together

Enable the required number of capture channels in **Audio**. Make a separate audio track for each source. Assign the intended mono sockets or stereo pairs and arm each track with its **R** button. Check each source individually with the others quiet. Press **R** to record, stop with **Esc**, then solo each clip to verify its source and channel order. Check that all takes have the same start and length. Use a short loop with **Shift+R** to check repeated takes. Watch the drop counter and leave headroom for extra disk traffic.

## Check a MIDI controller

Run `aconnect -i` from alsa-utils. Open **M** in Fretwork, choose the controller in **Input** and start with **All channels**. Check note-on, release, sustain and the velocity readout. Assign a physical knob with **Learn CC** and check the target value. If the device appears after opening the list, close and reopen Live MIDI. If the list shows only Computer keyboard, check the device connection and availability of `/dev/snd/seq` in your desktop session.

## Errors

- **Drops increase**. Increase the buffer and use a single device for both directions. The counter includes input queue discontinuities on SDL or server-reported xruns on JACK. It cannot detect every hardware failure.
- **Device disappears**. Stop, reconnect the interface and reopen Audio. Check the partial file in Takes. A hardware or driver failure can leave a partial or silent recording.
- **Monitoring doubles the sound**. Choose one monitoring path. Turn off MON when using the interface's direct monitor.
- **Plug-in is unavailable**. Reopen in safe mode, then check the native binary path and supported bus layout. Saved normalized controls depend on the parameter order of the installed version.

For reproducible reports, record the interface model, firmware if known, kernel, backend, graph profile, sample rate, buffer, enabled channels, recording offset, observed drops and steps. Keep personal session files and proprietary plug-in binaries private.
