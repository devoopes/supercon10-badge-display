# Panel test

How fast can the Billboard badge's e-paper screen change, and what does it cost in looks? This small
program measures that on a real badge. It's separate from the weather firmware, and useful if you're
writing your own: a menu, a clock, a game.

**Short answer:** the panel's own full refresh takes 33 seconds. With a short waveform, black and white
changes take 0.3 to 1.2 seconds, with some ghosting. Dark gray on part of the screen takes 0.1 seconds.

It's for **driver B** panels (E2969JS0B1). It checks first, and draws nothing on the other kind (driver 8,
E2969JS084), which needs a different waveform. Both kinds were shipped, and they look the same from outside.

## Run it

It replaces what's on the badge, and puts nothing back. To get the weather back, flash it again (see
[Flash a badge](../README.md#flash-a-badge)). There's no Wi-Fi in it, so its image has no passwords.

1. Get ESP-IDF v5.5.2, as in [Start here](../README.md#start-here), and turn it on:

   ```bash
   . ~/esp/esp-idf-v5.5.2/export.sh
   ```

2. In this folder, build it:

   ```bash
   idf.py build
   ```

3. Hold **BOOT**, press and release **RESET**, release **BOOT**. Then flash it, with your badge's port, and press
   **RESET**:

   ```bash
   (cd build && esptool.py --chip esp32s3 --port /dev/cu.usbmodem2101 --before no_reset --after no_reset write_flash @flash_args)
   ```

4. Watch the results:

   ```bash
   idf.py -p /dev/cu.usbmodem2101 monitor --no-reset
   ```

Press **A** for the looks tests or **B** for the timing tests, which take about two minutes each, or **Menu+** for the
fastest tests, which take about two. The top left of the
screen says which test drew it: the button's letter, then the test's number. B ends with a
slow refresh that clears the screen, leaving only its letter.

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
| F1 | Menu+ | A square moves in 12 steps. Only pixels that change are driven, for 10 of 20 frames |
| F2 | Menu+ | The same, but only the square's 160 rows (of 672) are sent and scanned |
| F3 | Menu+ | As F1, driven for 9 of 10 frames |
| F4 | Menu+ | As F3, but only the square's rows |
| F5, F6, F7 | Menu+ | As F4, with each frame run 2, 3 and 4 times |

## Results

One driver B badge, on 2026-12-30, at room temperature. Yours may differ.

| Test | Sending the picture | Waveform | Total |
| --- | --- | --- | --- |
| T1 | 65 ms | 31.2 s | 33.3 s |
| T2, from a cold start | 65 ms | 1.16 s | 3.3 s |
| T3, T4, T5 | 66 ms | 1.16 s | 1.23 s per step |
| E1, E2: six pulls to white | | | 9.0 s |
| E3, E5: one pull per step | | | 1.23 s per step |
| E4: two pulls per step | | | 2.39 s per step |
| F1 | 65 ms | 583 ms | 0.66 s per step, black |
| F2 | 16 ms | 170 ms | 0.20 s per step, gray |
| F3 | 65 ms | 292 ms | 0.37 s per step, black |
| F4 | 16 ms | 85 ms | 0.12 s per step, gray |
| F5 | 16 ms | 170 ms | 0.20 s per step, dark gray |
| F6 | 16 ms | 255 ms | 0.28 s per step, black |
| F7 | 16 ms | 340 ms | 0.37 s per step, black |

What that means:

- **Keep the panel on while someone is using it.** Starting it costs about 2.2 seconds.
- **The waveform and the number of rows set the time.** Changing fewer pixels in a row isn't any faster, but scanning
  fewer rows is: a frame takes 29 ms for all 672 rows, and 8.5 ms for 160.
- **Black needs time.** A changing pixel is gray after 0.08 seconds of drive (F2, F4), dark gray after 0.15 (F5), and
  black after 0.23 (F6). So F6 is the fastest that gives black. More drive (F7) makes it only slightly deeper.
- **One normal short pull gives dark gray.** The stronger waveform gives solid black in the same time.
- **Going from black to white leaves a faint ghost,** even with the stronger waveform, and ghosts add up. Pull the
  whole screen to white now and then, and do a full refresh once in a while.
- **Red needs the slow refresh.**
- **At least 8 pixels at each edge** are hidden by the case.
