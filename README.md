# supercon10-badge-display

A standalone e-paper weather dashboard for the Hackaday Supercon 2026 **Billboard badge**
(ESP32-S3, 9.7" black/white/red e-paper). The badge fetches everything itself over
Wi-Fi: no server, no Home Assistant. It updates once a night and sleeps the rest of
the time.

Each badge shows one place at a time and stays on it. Press a button to choose another. Which
places, and which Wi-Fi, come from a private settings file that stays out of this repo.

| A mountain town, with its highway | A city, with its train line |
| --- | --- |
| ![South Lake Tahoe screen](docs/screens/tahoe.png) | ![Santa Monica screen](docs/screens/santa-monica.png) |

These are drawn by the badge's own code on a Mac, from live data on 2026-12-23, using the places in
[`config.example.yaml`](config.example.yaml).

**Want to add your state's roads or your city's trains?** See [CONTRIBUTING.md](CONTRIBUTING.md).

## Settings

Everything about your badges is in one file, `config.yaml`: Wi-Fi, places, and which badge shows
what. It lives in a folder called `badge-private`, **next to** this repo, so it can't be committed
by accident:

```
some-folder/
  <this repo>/
  badge-private/
    config.yaml         your settings, including Wi-Fi passwords
    update-keys.json    made for you, if you use updates over Wi-Fi
    relays/             made for you: what to copy to each server
```

1. Make the folder and copy the example:

   ```bash
   mkdir -p ../badge-private && cp config.example.yaml ../badge-private/config.yaml
   ```

2. Fill it in. The example explains every setting.
3. Check it. This names anything that's wrong, and shows what each badge will have:

   ```bash
   ./badge-config check
   ```

**Back up `config.yaml` and `update-keys.json`**, for example in a password manager. Nothing works
without the first. Without the second, badges need a USB flash to get updates again.

To keep the file somewhere else, set `BADGE_CONFIG` to its path. If it's missing or has a mistake,
builds, `./screen` and `./push-update` stop and say so before doing anything.

### Order of screens

Each badge has its own list, in button order, and its own first screen:

```yaml
badges:
  kitchen: {screens: [santa-monica, tahoe, loop], start: tahoe, wifi: [house]}
```

`start` is only used until someone presses a button. After that the badge remembers the place by
name, so you can reorder the list later without changing what it shows.

## Screens

Every screen has: the next 24 hours, today plus 6 days, regional highs/lows for three nearby
places, the moon phase and the next four phases, and a status box at the bottom with a phone
number to call and check.

| Status box | `kind` | Shows |
| --- | --- | --- |
| California highways | `caltrans` | Closures, chains, snow, work zones. The whole highway, or only a stretch you choose |
| LA Metro rail | `la_metro` | Service changes on one line, with your stations first |
| Chicago 'L' | `cta` | Alerts on the lines you choose, with your stations first |

### What red means

Red means "look at this". Black means normal.

- **Temperatures** at or above the place's `heat_f`, and snow.
- **Gusts** at or above its `gust_mph`, if set. 46 mph is the NWS wind-advisory level.
- **National Weather Service alerts**, if `nws_alerts` is on. They appear on the "NEXT 24 HOURS"
  line for the place itself, and under each nearby place.
- **Highways:** anything other than "no restrictions", or when Caltrans can't be read. A closed ramp
  or connector is listed in black. With `watch`, problems outside your stretch are listed in black too.
- **Metro / CTA:** service disruptions (heavy red border for no service, suspensions or
  major delays). Elevator outages at your stations and planned notes are listed in
  black. Metro counts alerts active now or starting within 48 hours. CTA counts alerts
  active now, and ignores elevator outages and minor notes away from your stations.

## Buttons

| Button | Does |
| --- | --- |
| **B** | Next location |
| **Menu+** | Previous location |
| **RESET** | Fetch the current location now |
| A, Menu− | Nothing (see below) |

Switching takes about 1–2 minutes: the badge joins Wi-Fi, fetches the new location, then
refreshes the panel, with the LEDs showing progress. Press once and wait; presses during
an update are ignored.

The chosen place is saved in flash. **It stays chosen through RESET and power loss.**
Flashing a full image clears it, so a freshly flashed badge begins on its `start` screen. Only the
chosen place is fetched at midnight; the others are only fetched when you switch to them.

### Why A can't go back

Between updates the ESP32-S3 is in deep sleep, almost entirely powered off. Only a small
always-on section stays awake, watching a timer and the pins wired to it (GPIO0–21).
The badge's designers put **B (GPIO16)** and **Menu+ (GPIO15)** on those pins, but
**A (GPIO39)** and **Menu− (GPIO40)** on pins outside it. While the badge sleeps, which
is nearly all the time, nothing is listening to A or Menu−, so pressing them does
nothing. It's a wiring limit, not a software setting, which is why going back is on
Menu+.

## Updates and battery

- Fetches at 12:02 am local time, on RESET, and when you switch locations.
  A failed fetch retries in 15 minutes, then 1 hour, then every 3 hours until midnight.
- Sleeps between updates (deep sleep, about 23 h 58 min).
- **Clock:** every wake sets the time from a public NTP server (`pool.ntp.org`). The
  sleep timer runs on an on-chip oscillator that can be several percent off (about 4%
  slow seen here: the midnight update landed near 1 am). The badge measures that each
  night against NTP and corrects the next sleep, so it converges on 12:02 am within a
  night or two. A wake that comes early just sleeps again until midnight.
- The battery is a 3.7 V 1,800 mAh LiPo (NOVACELL 505060P). The nightly update costs
  roughly 1–2 mAh. The bigger drain is likely the eight LEDs, which are wired straight
  to the 3.3 V supply and draw a little current even when dark. That can't be switched
  off in software. The estimate is about 1–4 weeks per charge, still to be measured. Use USB
  power for permanent installs, or cut the LED supply (below) for long battery life.
- The battery percentage in the header is from the battery voltage; treat it as rough.

### Battery log

The badge saves its battery voltage on every wake, up to 180 entries (about six months of
nights), so battery life can be measured without a meter. To read it, plug in USB, run this,
and press **RESET**:

```bash
./battery
```

It lists each reading and, after at least 3 days and a 5% drop on battery, estimates how long
a charge lasts. `./battery -s log.txt` also saves the raw data. The history survives RESET and
an empty battery. **Flashing a full image erases it**, along with the saved screen choice. Updates
over Wi-Fi keep both.

### Longer battery life: cut the LED power trace

The eight LEDs are wired straight to the badge's 3.3 V supply (`leds_and_buttons.kicad_sch`
in Hackaday's repo), with no switch the ESP32 can control. Each LED's built-in controller
draws a little current all the time, even when the LED is dark. Together that's roughly a
few mA, far more than the chip in deep sleep (about 0.01 mA). **No firmware setting can turn
them off; only a cut can.** After cutting, Bud Lightbeer reported about **2 months**
estimated battery life.

**The path:** 3.3 V runs along the **back** of the board to each SAO port, goes through a
via to the **front** at the last port's VCC pin (**SAO 1**), then runs across the front to the
LED string. Cut it anywhere between SAO 1's VCC pin and the LEDs.

| Back, at SAO 1 | Front, at SAO 1 |
| --- | --- |
| ![Back of the board at SAO 1](docs/led-cut-back.png) | ![Front of the board at SAO 1](docs/led-cut-front.png) |

Three ways to do it:

1. **Back, at SAO 1.** The cut doesn't show from the front, but it also takes power from
   the SAO ports. Elliot Williams says all of them, because they share one 3.3 V rail on
   the front; Bud remembered only the rightmost one losing power. Either way this firmware
   uses no SAOs, so nothing is lost here.
2. **Front, on the trace from SAO 1's VCC pin to the LEDs.** The SAO ports keep power. The
   cut shows on the front; a Sharpie hides it.
3. **Front, under the SAO 1 connector.** Desolder the SAO 1 header, cut under its footprint,
   then solder the header back. The SAO ports keep power and the cut is hidden. This one takes
   the most work.

Afterwards:

- **Check it:** press **RESET**. The LEDs should stay dark through the whole update. With a
  multimeter, SAO 1's VCC pin should no longer connect to the LED string.
- **What you lose:** the LEDs. The screen still updates normally, but there's no progress
  display and no red LED when a step fails. The screen still shows failures, such as "No
  forecast yet" or "status unavailable".
- **To undo it:** bridge the cut with a blob of solder or a short wire.

Source: Elliot Williams and Bud Lightbeer in the Hackaday Supercon Discord `#badge-hacking`,
2026-11-24 and 25. The board images are Elliot's.

## LEDs

The LEDs light only after RESET, power-up or a button press. The midnight update stays
dark.

| LEDs | Meaning |
| --- | --- |
| 1st amber | Starting up |
| 1 blue, 2nd amber | Joining Wi-Fi and setting the clock |
| 2 blue, 3rd amber | Getting the forecast |
| 3 blue, 4th amber | Getting the status box (Caltrans / Metro / CTA) and NWS alerts |
| 4 blue, 5th amber | Panel refreshing: 35–100 s depending on the badge's panel |
| All 8 green for 1 s, then off | Done; sleeps until 12:02 am |
| One LED red for 3 s, then off | That step failed |

A red LED, by position:

- **2nd — Wi-Fi.** Check the networks in `config.yaml` and that
  the badge is in range of 2.4 GHz. The screen says "No forecast yet"; it retries
  every 15 minutes.
- **3rd or 4th — data.** Wi-Fi worked but a source didn't answer. A missing status box
  shows "status unavailable" in red with the phone number.
- **5th — screen.** The panel refresh failed. Press RESET to try again.

## Wi-Fi

A badge only joins networks compiled into it: the ones in its `wifi` list, tried in that order. 2.4
GHz only; the ESP32-S3 can't see 5 GHz networks. WPA2 and WPA3 Personal both work.

**The passwords end up inside every image you build, so never publish a `.bin`.** Anyone holding
a badge could also read them from it over USB.

To move a badge to a new home, add the network under `wifi`, add its name to that badge's list, and
flash or update the badge. The old networks keep working.

**If a Wi-Fi password is going to change,** list the network twice, once with each password, and
update the badges *before* you change it on the router:

```yaml
wifi:
  house: {ssid: "My House", password: "the old one"}
  house-new: {ssid: "My House", password: "the new one"}
```

## Updates over Wi-Fi

Badges sleep with Wi-Fi off, so an update can't reach one directly. Instead, each house runs a
small **relay** (a Docker container in [`relay/`](relay/)) that holds updates for the badges
there. You push to the relay from anywhere over Tailscale; the badge collects it at its next
wake, just after midnight, or when someone presses **RESET** or **B**.

```bash
./push-update kitchen
```

```bash
./push-update status
```

The first builds and sends an update. The second shows what each badge is running, its battery
and when it last checked in. `./push-update cancel kitchen` withdraws one not yet collected.

**If an update is bad**, the badge goes back by itself. The new version goes in a second slot
and has to join Wi-Fi, get the forecast, reach the relay and refresh the screen. If it doesn't,
or crashes, or hangs for 8 minutes, the old version comes back. The badge tries the same
version at most 3 times, once per wake. Screen choice and battery history are kept.

**What it can't fix:** a dead battery, or Wi-Fi that's down. See [Wi-Fi](#wi-fi) before changing a
password.

### Set up a relay

Needs Docker on Linux: the relay finds badges by broadcast, which needs host networking.
Docker Desktop doesn't pass broadcasts through, so there add `relay_address: "<LAN IP>:3139"`
to the badge in `config.yaml`, and in `compose.yaml` replace `network_mode: host` with
`ports: ["3139:3139"]`. The badge and the server must be on networks that can reach each other;
guest Wi-Fi often can't.

1. On the Mac, with the server's Tailscale address:

   ```bash
   ./push-update relay house 100.x.y.z
   ```

2. Copy `relay/` to the server. Then copy what's in `badge-private/relays/house/` into it: `.env`
   (a hidden file) and the `config/` folder.
3. On the server, in that folder:

   ```bash
   docker compose up -d --build
   ```

Don't forward port 3139 on the router. Tailscale and the local network are enough.

**Moving from port 8787:** relays and badges set up before 2026-12-24 used 8787, and the port is
built into the badge firmware. Update the relay first, with `OLD_PORT=on` in its `.env` so it
answers on both ports. Then push an update to each badge there, and remove the line once they
have all checked in on the new version.

### Weather page

The relay can also serve a web page with your places, their nearby forecasts, road and train status,
the moon and the next meteor shower. It's off unless the server's `.env` has this line:

```
WEBSITE=on
```

It also needs `config/places.json`, which says what to show. `./push-update relay` writes it, and
after you change `config.yaml`, this writes it again for every relay:

```bash
./push-update places
```

It has your places but no passwords. Copy it to the server's `config/` folder, then:

```bash
docker compose up -d --build --force-recreate
```

Open `http://<server>:3139`. Anyone on that network can see it. It fetches new data every 30 minutes
and keeps the last good copy, with its time, if a source fails. If the page breaks, or
`places.json` is missing, badge updates carry on without it.

### Add a badge

A badge needs **one last USB flash**, for the two-slot layout and its own key:

1. Add it under `badges` in `config.yaml`, with a `relay`. One entry per badge, even if two show the
   same screens. Its name can't change later.
2. `./push-update usb <badge>`, then flash the file it names at `0x0` (BRB first) and press
   **RESET**. This erases the saved screen choice and battery history, this once.

**Back up `badge-private/update-keys.json`.** It holds every badge's update key and the relay tokens.
Without it, a badge needs another USB flash. Updates are encrypted with the badge's key,
so the relay can't read the Wi-Fi passwords inside them or make an update of its own.

### Check-in history

Each relay keeps one line per check-in (time in UTC, badge, version, battery, Wi-Fi, state) in its
data volume, in `checkins-<year>.log`. Nothing deletes it, and rebuilding the container keeps it:

```sh
ssh <server> 'docker exec badge-relay sh -c "cat /data/checkins-*.log"'
```

### Show a badge in Home Assistant

`http://<server>:3139/v1/status` needs no password and has no secrets. In `configuration.yaml`:

```yaml
rest:
  - resource: http://127.0.0.1:3139/v1/status
    scan_interval: 900
    sensor:
      - name: Kitchen badge
        value_template: "{{ value_json.badges.kitchen.state }}"
      - name: Kitchen badge battery
        value_template: "{{ value_json.badges.kitchen.battery_volts }}"
        unit_of_measurement: V
        device_class: voltage
      - name: Kitchen badge last seen
        value_template: "{{ value_json.badges.kitchen.last_seen }}"
        device_class: timestamp
```

`127.0.0.1` works if Home Assistant's container also uses host networking; otherwise use the
server's LAN address.

## Flash a badge

There are no ready-made images, because each one has its owner's Wi-Fi inside. [Build](#build) yours
first.

1. Plug in USB. **BRB:** hold **BOOT**, press and release **RESET**, release **BOOT**.
2. Find the port: `ls /dev/cu.usbmodem*` (it changes between USB sockets).
3. Flash, with your badge's name and port:

   ```bash
   esptool --chip esp32s3 --port /dev/cu.usbmodem2101 --before no_reset --after no_reset write-flash 0x0 firmware/build-kitchen/kitchen-full.bin
   ```

4. Press **RESET**. The automatic reset after flashing doesn't work on this board.

Close any serial monitor first: only one program can use the USB port. The USB
connection drops during refreshes and while the badge sleeps; that's normal.

### Badges that had problems

Four things seen on real badges. In each case the flash itself went fine.

- **One half of the screen never finishes, and the picture doesn't change.** Hackaday's stock firmware
  hung the same way, so it wasn't this code: most likely a loose ribbon cable. It came back on its own
  days later. Don't put a badge like that somewhere hard to reach.
- **Scrambled, mirrored text (fixed).** Badges shipped with one of two panel types, driver 8 or driver B,
  which take pixel data in opposite bit orders. The firmware now reads the type from the panel.
- **Slow refreshes.** Driver-8 panels take about 97 s, against about 33 s, so the time limit is 240 s.
- **Stuck on the fifth LED (fixed).** On some panels the right half never reports "ready", though it draws
  fine. The firmware now goes ahead once one half has been ready on its own: 1 s before the drawing
  starts, 5 s after it ends. Another owner reports the same (Hackaday PR #37).

**Takeaway:** badges that look identical aren't. If one misbehaves, build it with
`-DPANEL_DIAGNOSTIC=1`, which tries four panel settings in turn and shows which one works.

## Build

Needs ESP-IDF v5.5.2 and a `config.yaml` (see [Settings](#settings)). Name the badge to build:

```bash
cd firmware && idf.py -B build-kitchen -DBADGE=kitchen build
```

The build prints the badge's screens and where each one's status comes from. Check that it's what
you meant. Give each badge its own `build-` folder.

Then make one file to flash:

```bash
cd firmware/build-kitchen && esptool --chip esp32s3 merge_bin -o kitchen-full.bin --flash_mode dio --flash_freq 80m --flash_size 8MB 0x0 bootloader/bootloader.bin 0x8000 partition_table/partition-table.bin 0xe000 ota_data_initial.bin 0x10000 billboard_weather_standalone.bin
```

For a badge with a relay, `./push-update usb kitchen` does both steps and turns on updates over Wi-Fi.

### Panel power

Every build switches the panel's supply (GPIO48, low = on) on for each refresh and latches
it off through deep sleep, and sends driver-B panels their booster command, as Hackaday's
firmware does.

### Fast refresh bench test

An experiment, not used by the weather screens yet. `-DFAST_TEST=1` builds a test that needs
no Wi-Fi: a normal full refresh, six updates that redraw only the changed pixels in the footer
(black and white, under a second of drawing each), then a full refresh at the panel's 31 C
setting, which other badge projects found scans faster. Driver-B panels only. Afterwards,
flash the badge's normal image again.

```bash
cd firmware && idf.py -B build-fast-test -DBADGE=kitchen -DFAST_TEST=1 build
```

### Previews on a computer

`./screen` downloads live data and draws a screen exactly as the badge would, then opens
the PNG:

```bash
./screen tahoe
```

Use any place in your `config.yaml`, by its name or an alias, or `all`. Images go to
`screens/<name>.png`, which is gitignored. `-o file.png` picks the
path, `-n` doesn't open it, and `-k` keeps the downloaded data.

To render from saved data instead, build and run the preview tool directly:

```bash
cd firmware/host && make
```

```bash
./preview loop forecast.json cta-alerts.json out.ppm
```

Usage is at the top of `firmware/host/preview.c`.

### Tests

```bash
./tests/run
```

This runs every road and train source on saved replies, in both the badge's C and the weather page's
Python, and checks that they agree. Run it after changing a source.

## Data sources

| Data | Source |
| --- | --- |
| Forecasts | [Open-Meteo](https://open-meteo.com) (CC BY 4.0) |
| Weather alerts | National Weather Service, `api.weather.gov` |
| California highways | Caltrans highway conditions, `roads.dot.ca.gov` |
| LA Metro rail | LA Metro alerts JSON behind metro.net's alerts page (undocumented) |
| CTA 'L' | CTA Customer Alerts API (no key) |
| Moon | Calculated on the badge |
| Meteor showers | Calculated on the badge. Nine major annual showers, peak positions and rates from the [International Meteor Organization](https://www.imo.net) calendars. The rate is the best case under a perfect dark sky; the date is the evening the peak night starts, in red ("Tonight") on the day. |

## Layout

| Path | What |
| --- | --- |
| `config.example.yaml` | Every setting, explained |
| `badge-config` | Checks your `config.yaml`, and turns it into what the builds need (code in `tools/`) |
| `firmware/` | ESP-IDF project: `main/` (code), `sources/` (one file per road or train source), `host/` (Mac preview build), `tools/` (font generator) |
| `screen` | Draws any screen on a Mac from live data (`./screen tahoe`) |
| `battery` | Reads a badge's battery history over USB (`./battery`) |
| `push-update` | Updates a badge over Wi-Fi |
| `relay/` | Docker container that holds updates until a badge wakes, and the weather page. `sources/` has the Python half of each source |
| `tests/` | Saved replies and what to expect from them |

## License

[MIT](LICENSE). A few parts keep their own terms: see [THIRD_PARTY.md](THIRD_PARTY.md).
