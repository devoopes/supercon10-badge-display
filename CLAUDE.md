# supercon10-badge-display

Standalone e-paper weather dashboard firmware for the Hackaday Supercon 2026 Billboard
badge (ESP32-S3). The README is the full guide; this is the short version for Claude.

## Rules

- **Never commit a `.bin`, a password or a real home.** Every image has Wi-Fi passwords inside. Turn on the
  leak check once per clone: `git config core.hooksPath tools/hooks`. Don't skip it with `--no-verify`.
- **Private data goes in `../badge-private/`, never in the repo:** Wi-Fi, places, badges
  (`config.yaml`), `update-keys.json` and `BADGES.md`. `./badge-config path` shows where it is; from a
  worktree it's next to the main checkout. Never print passwords from it. Use the example config's
  places in code, comments, tests and docs.
- Badge history goes in `badge-private/BADGES.md`, one row per badge, keyed by MAC address. Update it
  whenever a badge is flashed, moved or behaves oddly.

## Setting up someone's badge for the first time

Go one step at a time, and check each before the next. Follow "Start here" in the README; this is what it leaves out.

1. **Check what's there:** `~/esp/esp-idf-v5.5.2`, `../badge-private/config.yaml`, free space. Install only what's missing,
   and ask first: ESP-IDF is a few GB.
2. **Config:** if they were given a `config.yaml`, put it in `../badge-private/`. Otherwise copy the example and ask where
   they live, which three places nearby they care about, and which road or train.
3. **Wi-Fi:** have them type the name and password into the file themselves. Never ask for the password in chat, and never
   print the file. It must be a 2.4 GHz network.
4. `./badge-config check`, then `./screen -l ridge <place>`, and ask whether the screen looks right.
5. **Back up the badge first** if it still has its original firmware and they may want it back. In flashing mode (BRB):
   `esptool.py --chip esp32s3 --port <port> --before no_reset --after no_reset read_flash 0 0x800000 <file outside the repo>`
6. **Build, then flash** (below). Ask for BRB before flashing, and for RESET after. Flashing replaces everything on the badge.
7. **Watch the first start.** The LEDs show progress, and the first screen takes one to two minutes. If it says
   "Could not join Wi-Fi", check the name, the password and 2.4 GHz.

They don't need a relay, Docker or a server. Those are only for updating without a cable.

## Vocabulary

- **BRB:** hold **BOOT**, press and release **RESET**, release **BOOT**. This puts the badge
  into flashing mode. Ask for it before flashing; the badge isn't reachable otherwise.
- After flashing, the user must press **RESET**; the automatic reset doesn't work on
  these boards.

## Build and flash

- ESP-IDF **v5.5.2**. Build, with a badge name from `config.yaml`:

  ```bash
  cd firmware && idf.py -B build-<badge> -DBADGE=<badge> build
  ```

- `tools/badge_config.py` turns `config.yaml` into C in the build folder. Screens, their order, the
  first screen and Wi-Fi all come from there; there are no per-site files or flags.
- Don't rename a badge in `config.yaml`: its update key is tied to the name.
- Run `. ~/esp/esp-idf-v5.5.2/export.sh` first in each new shell; it also provides `esptool.py`.
- Then `esptool.py merge_bin` in the build folder; the command is in the README. Don't commit images.
- Flash with `--before no_reset --after no_reset write_flash 0x0 <image>`. The port is
  `/dev/cu.usbmodem*` and changes between USB sockets. Only one program can hold the port.
- The full image erases the saved screen choice, so the badge restarts on its `start` screen.
- `extra` in a place picks the corner of the ridge layout: a module in `firmware/extras/` (moon, tides, lake).
- Previews on a Mac without a badge: `./screen <place>|all` (uses `firmware/host/`).
  Check layout changes with it before flashing.

## Road and train sources

- One module per source: `relay/sources/<kind>.py` (settings, web address, weather page) and
  `firmware/sources/<kind>.c` (badge). Change both together, then run `./tests/run`. `CONTRIBUTING.md`
  explains them; keep it up to date.
- A reply that isn't recognized must show "status unavailable", never "all clear".

## Updates over Wi-Fi

- `./push-update <badge>` sends one through the relay at that badge's house; `usb <badge>` builds
  the one-time USB image. See the README. Pushing changes a live badge, so ask the user first.
- `badge-private/update-keys.json` is secret and not in Git. Never print it, commit it or regenerate it.
- Before changing Wi-Fi, the update check or the trial logic (`update.c`, end of `app_main`),
  remember some badges can't be reached by cable. Test on one that can, including `--fail`.
- `otadata` must stay below 0x10000 in `partitions.csv`, or a USB flash could boot an old update.

## Hardware facts that shape the code

- Only GPIO0–21 can wake the chip from deep sleep. B (GPIO16) and Menu+ (GPIO15) can;
  A and Menu− can't.
- Two panel types (driver 8 / driver B) need opposite bit orders. They're detected at
  runtime; don't hard-code one.
- One half's BUSY signal can stick low on a panel that draws fine. `wait_ready()` in `panel.c`
  goes ahead after a short grace period; don't make it wait for both again.
- The 8 LEDs are on 3.3 V with no switch. Their idle draw can't be fixed in firmware;
  see "cut the LED power trace" in the README.
- The sleep timer runs about 4% slow. The firmware calibrates it against NTP each night.
