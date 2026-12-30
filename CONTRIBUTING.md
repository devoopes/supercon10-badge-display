# Contributing

Thanks for helping. The most useful contribution is a **new status source**: the box at the bottom
of each screen shows a road or train line, and today it knows Caltrans, LA Metro, Chicago's CTA and
Dallas-Fort Worth's A-train and TEXRail.
Yours could be Nevada's roads or your city's subway. This page shows how to add one.

Fixes and other ideas are welcome too. For anything big, open an issue first.

## Before you start: keep private things private

This is a public repo, and a badge's settings say where someone lives.

- Your Wi-Fi, places and badges go in `badge-private/config.yaml`, **next to** this repo, never in it.
- **Never commit a `.bin` file you built.** Your Wi-Fi password is inside it.
- **Turn on the leak check:** `git config core.hooksPath tools/hooks`. Before each push it looks for your
  own Wi-Fi, keys and places, and stops the push if it finds any.
- Screenshots show the place names from your config. For a pull request, draw them with the
  example config (below).

## Set up

You need a Mac or Linux, Python 3.10 or later, and a C compiler. To build firmware you also need
[ESP-IDF v5.5.2](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32s3/get-started/). The
tests and previews only use one file from it (cJSON). They look for it in `~/esp/esp-idf-v5.5.2`, or
wherever `IDF_PATH` points.

You can do everything here with the example config, without a badge:

```bash
export BADGE_CONFIG=$PWD/config.example.yaml
```

```bash
./badge-config check
```

```bash
./tests/run
```

```bash
./screen loop
```

The last one downloads live data and draws a screen exactly as a badge would. It converts the
picture with `sips` on a Mac, or ImageMagick (`magick`) elsewhere.

## How a status source works

```
config.yaml          kind: caltrans, highway: US 50
     |
relay/sources/caltrans.py      checks those settings, and makes the web address
     |
     +--> firmware/sources/caltrans.c      the badge downloads that address and reads the reply
     +--> relay/sources/caltrans.py        the weather page does the same with parse()
```

Every source ends with the same four things: a **level**, a **headline**, some **details**, and
optionally the source's own timestamp. The drawing code only sees those, so you never touch it.

| Level | Use it for | Looks like |
| --- | --- | --- |
| clear | Nothing reported | Black |
| minor | Things worth a note: an elevator, a closed ramp | Black |
| alert | Delays, lane closures, advisories | Red |
| severe | Closed, no service, chains, snow | Red, heavy border |
| unknown | The reply couldn't be read | Red, "status unavailable", phone number |

**One rule matters more than the others: never let a reply you don't understand look like "all
clear".** Websites change without warning. If the page isn't what you expect, stop, and the badge
shows "status unavailable" with a phone number to call.

## Add a source, step by step

This example adds Nevada's roads as `nevada_dot`. Copy the closest existing source: `caltrans` reads
a web page (HTML); `la_metro` and `cta` read JSON; `dfw_rail` reads RSS.

### 1. Look at the data first

Save a few real replies: a quiet day, a bad day, and an error page if you can get one. Check that:

- it works over **https** with a plain GET request
- a reply is **under 128 KB**, the most a badge will read. If it's longer but lists the newest first, set `newest_first`
  at the end of your `source_t`, and show "status unavailable" when the part you got doesn't go back far enough
- the site's terms allow it. Badges ask about once a day; the weather page asks every 30 minutes

If it needs an API key, open an issue before you build it. There's no support for keys yet, and a
key must never end up in this repo.

### 2. Describe it in Python: `relay/sources/nevada_dot.py`

```python
"""Nevada DOT road conditions."""
from . import result, tidy

PHONE = "511"                        # Shown so people can call and check
CREDIT = "Road: Nevada DOT"          # For the small print at the bottom of the screen
OPTIONS = {"highway": "text", "counties": "list, optional"}   # What config.yaml can say


def check(options):
    """Optional. Raise ValueError, in plain words, if a setting can't be right."""
    if not options["highway"].startswith(("I ", "US ", "SR ")):
        raise ValueError(f"highway must look like I 80 or US 50, not {options['highway']!r}")


def url(options):
    return "https://roads.example.com/?road=" + options["highway"].replace(" ", "")


def parse(text, options, now):
    """Reads a reply. Raise any error if it isn't what you expect."""
    ...
    return result("alert", "restrictions reported", ["Details, most important first"], as_of="")
```

`OPTIONS` values are `"text"`, `"list"`, or either one with `", optional"`. Everything arrives as
text, even numbers. `now` is the time in Unix seconds.

This file is required, because the builds use it too. `parse()` is optional: without it, the source
works on badges, but the weather page says "status unavailable". Please include it if you can.

### 3. Read it on the badge: `firmware/sources/nevada_dot.c`

```c
// Nevada DOT road conditions. Options: highway ("I 80"), and optionally counties.
#include "source.h"

#include <string.h>

static void parse(char *reply, const option_t *options, time_t now, status_t *out)
{
    const char *highway = option(options, "highway");    // "" if it isn't set
    // Not what you expected? Just return. The badge shows "status unavailable".
    if (!strstr(reply, highway)) return;

    source_set(out, STATUS_ALERT, "RESTRICTIONS REPORTED");
    source_add(out, "Details, most important first");
}

const source_t source_nevada_dot = {
    "Nevada road conditions",        // "... could not be checked. Call 511 for current conditions."
    "Nevada DOT",                    // "... report as of 8:15 AM", if you fill in out->as_of
    "Nevada road information",       // Small print if you don't
    parse,
    SOURCE_ROAD,                     // Or SOURCE_TRAIN: the picture beside it
};
```

- The file name, the Python file name and the `source_` name must match. The build finds the file
  by itself.
- [`source.h`](firmware/sources/source.h) has helpers: `option`, `in_list`, `has_word`, `tidy`,
  `first_sentence`. Lists arrive joined with commas: `"Washoe,Elko"`.
- The fonts only have plain ASCII, so no accents or curly quotes.
- Details are cut at about 600 characters, and the screen shows two lines. **Judge the whole reply
  before you shorten it,** so a closure at the end isn't missed.
- Memory is tight. Work inside `reply` (you may change it) instead of copying it, and make big
  arrays `static`.

### 4. Test it: `tests/sources/nevada_dot/`

Put your saved replies there, with a `cases.json` that says what to expect:

```json
[
 {"name": "I 80 closed by snow", "file": "closed.html", "options": {"highway": "I 80"},
  "level": "severe", "headline": "closed", "shows": ["Donner"], "hides": ["No restrictions"]},
 {"name": "the page was redesigned", "file": "changed.html", "options": {"highway": "I 80"},
  "level": "unknown"}
]
```

```bash
./tests/run nevada_dot
```

This runs your C and your Python on the same replies and fails if they disagree. It also runs the C
with memory checks on. `headline`, `shows`, `hides` and `now` (Unix time) are optional.

Please include at least: nothing reported, each level you use, and one reply that isn't what you
expect. Look for these too, since they've caught us out:

- one area saying "no restrictions" while another has a closure
- a closed ramp or elevator reported as if the whole road or line were closed
- a list with only one item sent as a single object
- a short word inside a longer one, like "ice" in "service"

### 5. Show how to use it

Add a commented example to `config.example.yaml`, your source to the README's list, and a row to its
data sources table. Then look at it on a screen: add a place that uses it to your own config and run
`./screen <place>`.

## Add a layout

A layout is one file in `firmware/layouts/` that draws a whole screen. Nothing else needs changing:

1. Copy `classic.c` to `firmware/layouts/<name>.c` and rename `layout_classic` at the bottom to `layout_<name>`.
2. Change what it draws. [`layout.h`](firmware/layouts/layout.h) lists the shared pieces: icons, text, and the rules
   for what turns red. Use those rules, so every layout warns about the same things.
3. Look at it with `./screen -l <name> all`. Try a stormy day, a calm one, and missing data too.
4. Choose it with `layout: <name>` under a badge in `config.yaml`.

## Add an extra

An extra is what a place shows in the corner of the `ridge` layout: the moon, the tides or a lake.

1. Copy `tides.c` (one download), `lake.c` (three) or `moon.c` (which doesn't) to `firmware/extras/<kind>.c`, and rename
   `extra_...` at the bottom to `extra_<kind>`. [`extra.h`](firmware/extras/extra.h) explains the three functions.
2. Add it to `EXTRAS` in `tools/badge_config.py`: its credit line, and a pattern for each setting.
3. If the reply isn't what you expect, return false from `read`, and say so on the screen.
4. Choose it with `extra: {kind: <kind>, ...}` under a place, and look at it with `./screen -l ridge <place>`.

## Change something else

| To change | Look in |
| --- | --- |
| What config.yaml accepts | `tools/badge_config.py`, and explain it in `config.example.yaml` |
| How screens look | `firmware/layouts/`: one file per layout. Then `./screen -l <layout> all` |
| Icons, text and the red rules, shared by all layouts | `firmware/main/render.c` |
| The weather page | `relay/page.html` (layout), `relay/website.py` (data), `relay/extras.py` (tides, lakes, adjusted lows; the same rules as the badge) |
| The e-paper panel | `firmware/main/panel.c`. Needs testing on a real badge; say which panel type |
| Updates over Wi-Fi | `relay/relay.py`, `firmware/main/update.c`, `push-update`. A mistake here can cut off a badge that nobody can reach by cable, so test a good update *and* a bad one (`--fail`) |

## Send it

Before you open a pull request:

- [ ] `./tests/run` passes, and so does `./tests/screens` if you changed how anything looks
- [ ] The firmware builds with the example config:

  ```bash
  cd firmware && idf.py -B build-example -DBADGE=kitchen build
  ```

- [ ] `git status` shows no `.bin`, `config.yaml`, passwords or personal addresses
- [ ] The description says what you tested, and whether it was on a real badge

Keep it to one change per pull request, and match the style around it: short functions, plain
words, and comments that say *why*.

By contributing, you agree that your work is under this repo's [MIT license](LICENSE). If you copy
code from somewhere else, say so and add it to [THIRD_PARTY.md](THIRD_PARTY.md). Most of this repo
was written with an AI assistant, and you can use one too, as long as you've read and tested what
you send.
