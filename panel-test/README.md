# Panel test

How fast can the Billboard badge's e-paper screen change, and what does it cost in looks? This small
program measures that on a real badge. It's separate from the weather firmware, and useful if you're
writing your own: a menu, a clock, a game.

**Short answer:** the panel's own full refresh takes 33 seconds. With a short waveform, black and white
changes take 1.2 seconds, with some ghosting.

It's for **driver B** panels (E2969JS0B1). It checks first, and draws nothing on the other kind (driver 8,
E2969JS084), which needs a different waveform. Both kinds were shipped, and they look the same from outside.

## Run it

It replaces what's on the badge, and puts nothing back. To get the weather back, flash it again (see
[Flash a badge](../README.md#flash-a-badge)). There's no Wi-Fi in it, so its image has no passwords.

1. Get ESP-IDF v5.5.2, as in [Start here](../README.md#start-here), and turn it on:

   ```bash
   . ~/esp/esp-idf-v5.5.2/export.sh
   ```

2. In this folder, get the short waveform. It comes from Hackaday's badge repo, which had no license when this was
   written, so it isn't copied here:

   ```bash
   ./get-waveform
   ```

3. Build it:

   ```bash
   idf.py build
   ```

4. Hold **BOOT**, press and release **RESET**, release **BOOT**. Then flash it, with your badge's port, and press
   **RESET**:

   ```bash
   (cd build && esptool.py --chip esp32s3 --port /dev/cu.usbmodem2101 --before no_reset --after no_reset write_flash @flash_args)
   ```

5. Watch the results. The LED is on while a test runs:

   ```bash
   idf.py -p /dev/cu.usbmodem2101 monitor --no-reset
   ```

Press **A** for the looks tests or **B** for the timing tests. Each set takes a minute or two. The bars at the top left
of the screen say which test drew it.

## The tests

| Test | Button | What it does |
| --- | --- | --- |
| T1 | B | Full update with the panel's own waveform, in black, white and red |
| T2 | B | The same picture with the short waveform |
| T3 | B | A square moves in 6 steps. The panel stays on, and every pixel is driven |
| T4 | B | The same, but pixels that don't change are left alone |
| T5 | B | As T3, with red's drive replaced by black's |
| E1 | A | Six pulls to white, then a black and white picture |
| E2 | A | The same with a stronger waveform: black and white are driven for the whole pull |
| E3, E4 | A | A moving square with one pull for each step, then with two |
| E5 | A | A moving square with one pull and the stronger waveform |

## Results

One driver B badge, on 2026-11-08, at room temperature. Yours may differ.

| Test | Sending the picture | Waveform | Total |
| --- | --- | --- | --- |
| T1 | 66 ms | 31.1 s | 33.3 s |
| T2, from a cold start | 66 ms | 1.16 s | 3.4 s |
| T3, T4, T5 | 66 ms | 1.16 s | 1.23 s per step |
| E1, E2: six pulls to white | | | 8.9 s |
| E3, E5: one pull per step | | | 1.23 s per step |
| E4: two pulls per step | | | 2.39 s per step |

What that means:

- **Keep the panel on while someone is using it.** Starting it costs about 2.2 seconds.
- **The waveform sets the time, not the picture.** Changing fewer pixels isn't any faster.
- **One normal short pull gives dark gray.** The stronger waveform gives solid black in the same time.
- **Going from black to white leaves a faint ghost,** even with the stronger waveform, and ghosts add up. Pull the
  whole screen to white now and then, and do a full refresh once in a while.
- **Red needs the slow refresh.**
- **At least 8 pixels at each edge** are hidden by the case.
