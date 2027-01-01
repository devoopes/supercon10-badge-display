# supercon10-badge-display

A standalone e-paper weather dashboard for the Hackaday Supercon 2026 **Billboard badge**
(ESP32-S3, 9.7" black/white/red e-paper). The badge fetches everything itself over
Wi-Fi: no server, no Home Assistant. It updates every 6 hours on USB power, or once a night
on battery, and sleeps the rest of the time.

Each badge shows one place at a time and stays on it. Press a button to choose another. Which
places, and which Wi-Fi, come from a private settings file that stays out of this repo.

<table>
  <tr>
    <th width="50%">A mountain town, with its highway</th>
    <th width="50%">A city, with its train line</th>
  </tr>
  <tr>
    <td><img src="docs/screens/tahoe.png" alt="South Lake Tahoe screen"></td>
    <td><img src="docs/screens/santa-monica.png" alt="Santa Monica screen"></td>
  </tr>
</table>

These are drawn by the badge's own code on a Mac, from live data on 2026-12-30, using the places in
[`config.example.yaml`](config.example.yaml) and the `ridge` layout.

**Want to add your state's roads or your city's trains?** See [CONTRIBUTING.md](CONTRIBUTING.md).

## Start here

To put this on your badge you need a Mac, Linux or Windows computer, a USB-C cable that carries data, the name and
password of a 2.4 GHz Wi-Fi network, and about 4 GB of free space.

**On Windows?** Follow [Windows](#windows) instead of the steps below. The commands are different.

1. **Get ESP-IDF v5.5.2**, Espressif's tools for this chip. On a Mac, first `brew install cmake ninja dfu-util`
   ([other systems](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32s3/get-started/linux-macos-setup.html)).
   Use this exact folder, because the preview tools look there:

   ```bash
   git clone -b v5.5.2 --depth 1 --recursive --shallow-submodules https://github.com/espressif/esp-idf.git ~/esp/esp-idf-v5.5.2
   ```

   ```bash
   ~/esp/esp-idf-v5.5.2/install.sh esp32s3
   ```

2. **Make your `config.yaml`:** see [Settings](#settings).
3. **Turn on the leak check** if you might commit anything: `git config core.hooksPath tools/hooks`
4. **Look at your screen on the computer:** `./screen -l ridge <place>`
5. **[Build](#build)** it, then **[flash](#flash-a-badge)** it.

Using [Claude Code](https://claude.com/claude-code)? Start it in this folder and say "help me set up my badge".
[`CLAUDE.md`](CLAUDE.md) tells it how.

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

`start` is the badge's own screen. A button shows another place until midnight, and then the badge
goes back to `start`.

## Screens

Every screen has: the next 24 hours, today plus 6 days, regional highs/lows for three nearby
places, the moon phase and the next four phases, and a status box at the bottom with a phone
number to call and check.

The corner of the `ridge` layout is a module, chosen for each place with `extra` in `config.yaml`:

| `kind` | Shows |
| --- | --- |
| `moon` (the default) | The next new or full moon, and the next major meteor shower |
| `tides` | The next four high and low tides, at a station from [NOAA's tide map](https://tidesandcurrents.noaa.gov) |
| `lake` | One of the Great Lakes: water temperature, and the highest waves today, tomorrow and later in the week. 4 feet or more is red. In winter it shows ice cover, and no waves when it's mostly ice |

| Status box | `kind` | Shows |
| --- | --- | --- |
| California highways | `caltrans` | Closures, chains, snow, work zones. The whole highway, or only a stretch you choose |
| LA Metro rail | `la_metro` | Service changes on one line, with your stations first |
| Chicago 'L' | `cta` | Alerts on the lines you choose, with your stations first |
| Dallas-Fort Worth commuter rail | `dfw_rail` | Rider alerts for the A-train or TEXRail. Not DART's lines or the TRE: their alerts need an API key |

### What red means

Red means "look at this". Black means normal.

- **Temperatures** at or above the place's `heat_f`, and snow.
- **Gusts** at or above its `gust_mph`, if set. 46 mph is the NWS wind-advisory level.
- **National Weather Service alerts**, if `nws_alerts` is on. They appear on the "NEXT 24 HOURS"
  line for the place itself, and under each nearby place.
- **Highways:** anything other than "no restrictions", or when Caltrans can't be read. A closed ramp
  or connector is listed in black. With `watch`, problems outside your stretch are listed in black too.
- **Metro:** no service, with a heavy red border. Delays and other notices are black, because trains still run.
- **CTA:** service disruptions, with a heavy red border for no service, suspensions or
  major delays. Elevator outages at your stations and planned notes are listed in
  black. Metro counts alerts active now or starting within 48 hours. CTA counts alerts
  active now, and ignores elevator outages and minor notes away from your stations.
- **A-train and TEXRail:** delays, canceled trains and changed schedules, with a heavy red border when service is
  suspended. A delay counts for 6 hours unless the agency says trains are back on schedule. Suspensions and
  systemwide notices count for 24 hours after they're sent, so a notice about a holiday next week is gone by then.

## Buttons

| Button | Does |
| --- | --- |
| **B** | Next location, from its saved data |
| **Menu+** | Previous location, from its saved data |
| **RESET** | Fetch every location now |
| A, Menu− | Nothing (see below) |

Every update fetches all the badge's places and saves them, so switching needs no Wi-Fi and starts
refreshing the panel right away. "Updated" at the top right says when the data is from. If a place missed
its last update, the badge joins Wi-Fi and fetches again first. Press once and wait; presses during an
update are ignored.

**With no Wi-Fi**, the buttons and RESET show the saved data. It survives RESET and a dead battery, but
not a firmware update, which fetches everything again.

**At midnight the badge goes back to its `start` screen.** Until then the place you chose stays, even
through RESET and power loss. Midnight is by the badge's own `timezone`, below.

### Why A can't go back

Between updates the ESP32-S3 is in deep sleep, almost entirely powered off. Only a small
always-on section stays awake, watching a timer and the pins wired to it (GPIO0–21).
The badge's designers put **B (GPIO16)** and **Menu+ (GPIO15)** on those pins, but
**A (GPIO39)** and **Menu− (GPIO40)** on pins outside it. While the badge sleeps, which
is nearly all the time, nothing is listening to A or Menu−, so pressing them does
nothing. It's a wiring limit, not a software setting, which is why going back is on
Menu+.

## Updates and battery

- Fetches every place at 12:02 am and on RESET. On USB power it also fetches at 6:02 am,
  12:02 pm and 6:02 pm, and keeps the place that's on the screen.
  A failed fetch retries in 15 minutes, then 1 hour, then every 3 hours until the next daily update.
- **Time zone:** these times are by the clock where the badge lives, whatever place is on its screen. Set it for each
  badge in `config.yaml`, such as `timezone: America/Chicago`. Without it, the badge uses the zone of its `start`
  place. Daylight saving is handled on the badge.
- Sleeps between updates (deep sleep, about 24 hours, or 6 hours on USB).
- **Clock:** every wake sets the time from a public NTP server (`pool.ntp.org`). The
  sleep timer runs on an on-chip oscillator that can be several percent off. The badge measures
  that each night against NTP and corrects the next sleep, so it converges on 12:02 am within a
  night or two. A wake that comes early just sleeps again until it's time.
- The battery is a 3.7 V 1,800 mAh LiPo (NOVACELL 505060P). The nightly update costs
  roughly 1–2 mAh. The bigger drain is likely the eight LEDs, which are wired straight
  to the 3.3 V supply and draw a little current even when dark. That can't be switched
  off in software. Expect roughly 1–4 weeks per charge; that's an estimate. Use USB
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

Photos: [Elliot Williams (@hexagon5un)](https://github.com/hexagon5un), used with permission.

Three ways to do it:

1. **Back, at SAO 1.** The cut doesn't show from the front, but it also takes power from
   the SAO ports, probably all of them. This firmware doesn't use them, but any add-on you plug
   in would stay off.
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

Thanks to Elliot Williams and Bud Lightbeer for working this out.

## LEDs

The LEDs light only after RESET, power-up or a button press. The midnight update stays
dark.

| LEDs | Meaning |
| --- | --- |
| 1st amber | Starting up |
| 1 blue, 2nd amber | Joining Wi-Fi and setting the clock |
| 2 blue, 3rd amber | Getting the forecast |
| 3 blue, 4th amber | Getting the status box (Caltrans / Metro / CTA / DFW rail) and NWS alerts |
| 4 blue, 5th amber | Getting the badge's other places |
| 5 blue, 6th amber | Panel refreshing: 35–100 s depending on the badge's panel |
| All 8 green for 1 s, then off | Done; sleeps until 12:02 am |
| One LED red for 3 s, then off | That step failed |

A red LED, by position:

- **2nd — Wi-Fi.** Check the networks in `config.yaml` and that
  the badge is in range of 2.4 GHz. The screen shows the saved data, or "No forecast yet" if there is none; it retries
  after 15 minutes, then 1 hour, then every 3 hours.
- **3rd or 4th — data.** Wi-Fi worked but a source didn't answer. A missing status box
  shows "status unavailable" in red with the phone number.
- **6th — screen.** The panel refresh failed. Press RESET to try again. If it keeps happening,
  or the picture is scrambled, build with `-DPANEL_DIAGNOSTIC=1`: it tries four panel settings in turn
  and shows which one works.

## Wi-Fi

A badge only joins networks compiled into it: the ones in its `wifi` list, tried in that order. 2.4
GHz only; the ESP32-S3 can't see 5 GHz networks. WPA2 and WPA3 Personal both work.

**The passwords end up inside every image you build, so never publish a `.bin`.** Anyone holding
a badge could also read them from it over USB.

To move a badge to a new home, add the network under `wifi`, add its name to that badge's list, and
flash or update the badge. The old networks keep working.

**On a Mac you can keep Wi-Fi passwords in the Keychain** instead of `config.yaml`. Write
`password: keychain`, then store each one under its network's name:

```bash
security add-generic-password -U -a house -s badge-wifi -w
```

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
there. You push to the relay from your computer; the badge collects it at its next wake, just after
midnight (or every 6 hours, on USB), or when someone presses **RESET** or **B**.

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

1. On your computer, with the server's address:

   ```bash
   ./push-update relay house 192.0.2.10
   ```

2. Copy `relay/` to the server. Then copy what's in `badge-private/relays/house/` into it: `.env`
   (a hidden file) and the `config/` folder.
3. On the server, in that folder:

   ```bash
   docker compose up -d --build
   ```

Don't forward port 3139 on the router: the relay uses plain HTTP. To push from outside the house, use a
VPN.

### Weather page

The relay can also serve a web page with your places, their nearby forecasts, road and train status,
each place's tides or lake, the moon and the next meteor shower. It's off unless the server's `.env` has this line:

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

Open `http://<server>:3139`. Anyone on that network can see it. It fetches new data when
someone opens the page, at most every 10 minutes, and keeps the last good copy, with its time, if a
source fails. If the page breaks, or
`places.json` is missing, badge updates carry on without it.

### Add a badge

A badge's first flash has to be over USB. It sets up the two slots and the badge's own key:

1. Add it under `badges` in `config.yaml`, with a `relay`. One entry per badge, even if two show the
   same screens. Its name can't change later.
2. `./push-update usb <badge>`, then flash the file it names, as in
   [Flash a badge](#flash-a-badge). This erases the saved screen choice and battery history, this once.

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
first. On Windows, see [Windows](#windows).

1. Plug in USB and put the badge in flashing mode: hold **BOOT**, press and release **RESET**, release **BOOT**.
2. Find the port: `ls /dev/cu.usbmodem*` (it changes between USB sockets).
3. Flash, with your badge's name and port:

   ```bash
   esptool.py --chip esp32s3 --port /dev/cu.usbmodem2101 --before no_reset --after no_reset write_flash 0x0 firmware/build-kitchen/kitchen-full.bin
   ```

4. Press **RESET**. The automatic reset after flashing doesn't work on this board.

Close any serial monitor first: only one program can use the USB port. The USB
connection drops during refreshes and while the badge sleeps; that's normal.

## Build

On Windows, see [Windows](#windows).

Needs ESP-IDF v5.5.2 (see [Start here](#start-here)) and a `config.yaml` (see [Settings](#settings)). In each new
terminal window, first turn on ESP-IDF:

```bash
. ~/esp/esp-idf-v5.5.2/export.sh
```

Then name the badge to build:

```bash
cd firmware && idf.py -B build-kitchen -DBADGE=kitchen build
```

The build prints the badge's screens and where each one's status comes from. Check that it's what
you meant. Give each badge its own `build-` folder.

Then make one file to flash:

```bash
cd firmware/build-kitchen && esptool.py --chip esp32s3 merge_bin -o kitchen-full.bin --flash_mode dio --flash_freq 80m --flash_size 8MB 0x0 bootloader/bootloader.bin 0x8000 partition_table/partition-table.bin 0xe000 ota_data_initial.bin 0x10000 billboard_weather_standalone.bin
```

For a badge with a relay, `./push-update usb kitchen` does both steps and turns on updates over Wi-Fi.

### Windows

These are PowerShell commands. They build and flash a badge. `./screen`, `./battery`, `./push-update` and
`./tests/run` haven't been tried on Windows.

1. **Get Python 3.13.** ESP-IDF v5.5.2 needs a package, `windows-curses`, that has no build for Python 3.15. If you
   have [Python's install manager](https://docs.python.org/3/using/windows.html), this puts 3.13 in a folder of its own
   and leaves your usual Python alone. Keep the folder: ESP-IDF goes on using it.

   ```powershell
   py install --target=C:\Espressif\python313 3.13-64
   ```

   ```powershell
   Copy-Item C:\Espressif\python313\python.exe C:\Espressif\python313\python3.exe
   ```

2. **Get ESP-IDF v5.5.2** with [Espressif's installer](https://dl.espressif.com/dl/eim/), `eim`. It also needs
   [Git](https://git-scm.com/downloads/win). Use this exact version: a newer one, such as 6.x, isn't a substitute, but
   both can be installed. In one PowerShell window:

   ```powershell
   $env:PATH = "C:\Espressif\python313;$env:PATH"
   ```

   ```powershell
   eim install -i v5.5.2 -t esp32s3 -p C:\esp -n true -a false | Out-Host
   ```

   If it stops while installing Python packages, `eim fix -p C:\esp\v5.5.2\esp-idf -t esp32s3 -n true -a false | Out-Host`
   in the same window picks up from there.

3. **Make your `config.yaml`**, from this repo's folder, and fill it in. [Settings](#settings) explains it.

   ```powershell
   New-Item -ItemType Directory -Force ..\badge-private
   ```

   ```powershell
   Copy-Item config.example.yaml ..\badge-private\config.yaml
   ```

4. **Turn on ESP-IDF** in each new PowerShell window. The installer prints this path; yours may differ.

   ```powershell
   . C:\Espressif\tools\Microsoft.v5.5.2.PowerShell_profile.ps1
   ```

   This also makes v5.5.2 the installer's default. If you use another version too, `eim select <version>` changes it back.

5. **Check your settings:**

   ```powershell
   python badge-config check
   ```

6. **Build**, with your badge's name instead of `kitchen`. Use `idf.py`, not Visual Studio or plain CMake.

   ```powershell
   cd firmware
   idf.py -B build-kitchen -DBADGE=kitchen build
   ```

   If you already tried plain CMake and `idf.py` now stops with "Cannot load ... project_description.json", delete
   `CMakeCache.txt` and the `CMakeFiles` folder from `firmware`, then build again.

   Then make one file to flash:

   ```powershell
   cd build-kitchen
   esptool.py --chip esp32s3 merge_bin -o kitchen-full.bin --flash_mode dio --flash_freq 80m --flash_size 8MB 0x0 bootloader/bootloader.bin 0x8000 partition_table/partition-table.bin 0xe000 ota_data_initial.bin 0x10000 billboard_weather_standalone.bin
   ```

7. **Put the badge in flashing mode:** plug in USB, hold **BOOT**, press and release **RESET**, release **BOOT**.
8. **Find its port.** This lists only Espressif devices, so it leaves out other COM ports your computer has:

   ```powershell
   Get-PnpDevice -PresentOnly -Class Ports | Where-Object InstanceId -match 'VID_303A' | Select-Object FriendlyName
   ```

9. **Flash**, from the same `build-` folder, with your port. This replaces everything on the badge.

   ```powershell
   esptool.py --chip esp32s3 --port COM5 --before no_reset --after no_reset write_flash 0x0 kitchen-full.bin
   ```

   It should end with "Hash of data verified". If it can't connect, do step 7 again.

10. Press **RESET**. The first screen takes one to two minutes.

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
| Forecasts and air quality | [Open-Meteo](https://open-meteo.com) (CC BY 4.0) |
| Weather alerts | National Weather Service, `api.weather.gov` |
| California highways | Caltrans highway conditions, `roads.dot.ca.gov` |
| LA Metro rail | LA Metro alerts JSON behind metro.net's alerts page (undocumented) |
| CTA 'L' | CTA Customer Alerts API (no key) |
| A-train and TEXRail | DCTA's and Trinity Metro's rider alert emails, as RSS from `public.govdelivery.com` (no key) |
| Moon | Calculated on the badge |
| Overnight lows | Open-Meteo, or `low_model` in `config.yaml`: your own correction, learned from a thermometer near you |
| Great Lakes | Waves: Open-Meteo marine forecast. Water and ice: NOAA GLERL daily analysis, usually two days old |
| Tides | NOAA tide predictions, `api.tidesandcurrents.noaa.gov` (no key). Heights are above mean lower low water, like printed tide tables |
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
| `panel-test/` | A separate program that measures how fast the e-paper can change. [Its README](panel-test/README.md) has results |
| `tests/` | Saved replies and what to expect from them |

## License

[MIT](LICENSE). A few parts keep their own terms: see [THIRD_PARTY.md](THIRD_PARTY.md).
