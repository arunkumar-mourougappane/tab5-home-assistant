# tab5-home-assistant

A Home Assistant wall panel for the M5Stack Tab5 (ESP32-P4, 1280x720 touch display), built with
PlatformIO and the Arduino framework on the pioarduino platform.

## Status

This is a work in progress. The shipping firmware (`env:tab5`) is still the old dashboard. The new panel is
`env:live_home`: a home screen built from a saved profile, on live Home Assistant data. It runs on the
device but has no provisioning UI yet, so Wi-Fi and the token still come from `.env`.

| Target | What it is | State |
|---|---|---|
| `env:tab5` (`src/`) | Hard-coded dashboard that polls the Home Assistant REST API. Rooms and entities are listed in `include/config.h`. | The only shipping firmware. Scheduled to be replaced by `env:live_home`. |
| `env:live_home` (`live/home_main.cpp`) | The new panel. A card per room; a card opens a modal of that room's tiles in three groups (Room, Devices, Scenes). Climate, light, media, humidifier, purifier and vacuum tiles open a control sheet; plugs, fans, humidifiers and scenes also act on a tap. A clock screen with time, date, weather and today's high and low is the screensaver (after `panel.dim_after_s` without a touch) and can be the start screen; it has the time at boot from the board's RTC. A Settings sheet (button on the status card) sets the start screen, the dim timeout and the brightness. A top-right ribbon of symbols shows Home Assistant, Wi-Fi strength and battery, and opens a details card. With no saved profile it builds one from the registries and saves it (`live/provision.h`). `env:live_home_selftest` walks rooms, sheets, a Wi-Fi drop and the clock by itself and sends nothing. `env:live_home_clock` starts on the clock screen. | Working prototype on the device. Tapping by finger is only partly checked: see section 7 of the implementation map. |
| `env:gallery` (`gallery/`) | On-device LVGL 9.6 test bench: 10 device control sheets, asset checks, fps and heap logs over serial. | Prototype. Not connected to Home Assistant. |
| `env:live` (`live/main.cpp`) | The gallery's thermostat sheet on live Home Assistant data: finds the first `climate.*` entity, shows its state and sends the sheet's changes back as service calls. `env:live_selftest` adds three calls that set the thermostat to the values it already has. | Prototype. One entity, one sheet. |
| `env:live_lamp` (`live/lamp_main.cpp`) | The same for the lamp sheet: the first dimmable light that is not a group. `env:live_lamp_selftest` is the scripted variant. | Prototype. One entity, one sheet. |
| `env:storetest` (`probe/store_test.cpp`) | Saves a 70-entity profile to the board's flash, reads it back, damages the newest copy and loads again. | Check. Writes only `profile.a` and `profile.b`. |
| `env:probe` (`probe/`) | M1 spike. Joins Wi-Fi, authenticates to Home Assistant over WebSocket, fetches the registries and `get_states`, runs the device suggestion rules, subscribes to the chosen entities, and prints sizes, timings and heap over serial. | Spike. Prints numbers, no UI. |
| `env:native` | Host unit tests (Unity). No board needed. | Working. |

The new design is a registry-driven panel: connect to Home Assistant, pick what to show, build the
UI from that selection. The pure logic is in `lib/hacore` and tested on the host, the connection is
in `lib/hows`, and `env:live_home` puts them behind the gallery's widget toolkit. Not written: the
provisioning UI (choosing rooms and entities, entering Wi-Fi and the token on the device). Plugs and
door sensors have no sheet on purpose: a tap toggles a plug and a door sensor is read-only, so a sheet
would add nothing to the tile (their mocks stay in `env:gallery`).
Nothing in `gallery/`, `live/`, `probe/` or `lib/` is linked into `env:tab5`. Per-milestone status and the list of what
has not been verified is in [docs/design/05-implementation-map.md](docs/design/05-implementation-map.md).

## Setup

You need PlatformIO (CLI or the VS Code extension). The first build downloads the pioarduino
platform pinned in `platformio.ini` and the library dependencies.

Credentials live in a gitignored `.env` at the repo root. Copy `.env.example` and fill it in:

| Variable | Meaning |
|---|---|
| `HOMEASSISTANT_URL` | Base URL of your Home Assistant instance, in the form shown in `.env.example` |
| `HOMEASSISTANT_API_KEY` | A long-lived access token from your Home Assistant profile page |
| `WIFI_SSID` | Wi-Fi network name |
| `WIFI_PASSWORD` | Wi-Fi password |

`extra_script.py` runs before every device build and turns `.env` into `include/secrets.h`, which is
also gitignored. If `HOMEASSISTANT_URL`, `HOMEASSISTANT_API_KEY` or `WIFI_SSID` is missing, it prints
a warning and the firmware builds but cannot connect. `env:native` does not use credentials.

## Build, flash, test

Run these from the repo root. `env:tab5` is the default environment.

```sh
pio run -e tab5                  # build the legacy dashboard (same as plain `pio run`)
pio run -e tab5 -t upload        # flash it

pio run -e gallery               # build the LVGL gallery
pio run -e gallery -t upload     # flash it

pio run -e live_home             # build the new home screen app
pio run -e live_home -t upload   # flash it
pio run -e live_home_selftest -t upload   # scripted walk-through, sends nothing to Home Assistant
pio run -e live_home_clock -t upload      # starts on the clock screen
PERF_FLAGS="-DSTRIP_ROWS=36 -DLVGL_PSRAM -DJSON_PSRAM -DNEW_PSRAM -DTASK_PSRAM -DFAST_FLUSH -DFLUSH_TASK -DFAST_PPA" pio run -e live_perf -t upload   # frame-time benchmark, see docs/design/06-performance.md

pio run -e probe                 # build the M1 spike
pio run -e probe -t upload       # flash it

pio test -e native               # host tests, no board
```

Serial output is 115200 baud for every firmware. Capture it with:

```sh
pio device monitor -b 115200
```

Add `--port <device>` if more than one serial device is attached. Only one program can hold the
port at a time, so stop the monitor before flashing.

`env:live_home` keeps its profile in two files on the board's flash (`profile.a`, `profile.b`).
To rebuild it from Home Assistant once, build with `-DREPROVISION` added to `build_flags`; the flag
makes the next boot ignore the saved profile and save a new one. `-DPANEL_START=\"clock\"` overrides
the saved start screen (that is what `env:live_home_clock` does).

What to look for:

- Gallery: lines prefixed `[check]` (asset checks, ends with a summary line), `[a11y]` (touch
  targets under 72 px), `[sheet]` (build time, heap, fps per control sheet) and `[scene]` (fps and
  flush timing per scene). The line formats are described in
  [docs/design/05-implementation-map.md](docs/design/05-implementation-map.md) section 5.
- Probe: lines prefixed `[probe]`. It prints no host, token or entity names.
- Live home: lines prefixed `[live]` (boot, profile, link, heap), `[home]` (rooms, tiles) and `[sheet]`. They print counts, heap and timings,
  never entity names, room names or ids. The self-test build adds one line per step and the heap
  after it; a step that leaks shows as a lower number on the next round.

## Repository layout

```text
src/                  legacy dashboard (env:tab5): ha.cpp (REST polling), ui.cpp (M5GFX), main.cpp
include/              config.h, ha.h, ui.h (legacy); lv_conf.h (LVGL config used by the gallery);
                      secrets.h is generated and gitignored
gallery/              LVGL test bench (env:gallery) and the UI that env:live_home reuses: display and
                      touch glue, widget toolkit, 10 control sheets (three have live drivers:
                      thermostat, lamp, media, and one for humidifier, purifier and vacuum), the home screen (home.*), the clock screen
                      (clock.*), asset checks, scene runner
probe/                M1 spike firmware (env:probe)
live/                 firmware on live data: home_main.cpp (env:live_home, the panel), main.cpp
                      (env:live, thermostat), lamp_main.cpp (env:live_lamp), provision.h (builds
                      the first profile from the registries), common.h (Wi-Fi and lookup helpers)
lib/hacore/           pure C++ (ArduinoJson only), host-testable: capability rules, registry parsing
                      and joins, device suggestions, profile JSON, thermostat setpoint rules,
                      WebSocket frame codec, state store for subscribe_entities diffs, reconnecting
                      connection state machine, profile storage (two-slot, CRC), and the views that
                      turn an entity into what the screen shows: tile, climate, light, media, ctl (humidifier, purifier, vacuum), weather
lib/hows/             Arduino WebSocket client built on hacore's frame codec, and the core-0 task
                      that runs the Home Assistant session for the UI
test/                 Unity suites for env:native: test_hacore, test_profile, test_ws, test_state, test_session, test_url, test_climate, test_light, test_media, test_ctl, test_weather, test_store, test_tile
assets/               generated LVGL fonts and icons (C sources). Do not edit by hand
tools/assets/         generators for assets/ (Node: lv_font_conv, sharp; Python: fontTools)
docs/design/          design documents
extra_script.py       .env to include/secrets.h
platformio.ini        the environments (tab5, gallery, native, probe, storetest, live*, live_lamp*, live_home*)
```

`lib/hows` is Arduino-only and has no host tests; `pio test -e native` covers `lib/hacore` only.
Regenerating `assets/` needs the Inter font files and the tools in `tools/assets/`; the font
pipeline is described in [docs/design/04-fonts.md](docs/design/04-fonts.md). The generated sources
are committed, so you only need the tools to change fonts or icons.

## Docs and roadmap

Design documents are in [docs/design/](docs/design/README.md):

| Doc | Covers |
|---|---|
| [01-research.md](docs/design/01-research.md) | Research and what was verified against a live Home Assistant instance |
| [02-architecture.md](docs/design/02-architecture.md) | Protocols, data model, profile format, firmware modules, milestones |
| [03-ux-spec.md](docs/design/03-ux-spec.md) | Provisioning flow, dashboard layout, components, motion, accessibility |
| [04-fonts.md](docs/design/04-fonts.md) | Fonts, type scale and the font pipeline |
| [05-implementation-map.md](docs/design/05-implementation-map.md) | What exists today, layers, measured baselines, what is not verified |
| [06-performance.md](docs/design/06-performance.md) | Every memory and speed optimization, the reason for each, measurements, rejected experiments |

The roadmap (milestones M0 to M6) is in section 6 of
[02-architecture.md](docs/design/02-architecture.md#6-milestones); current status per milestone is in
section 1 of [05-implementation-map.md](docs/design/05-implementation-map.md).

## License

See [LICENSE](LICENSE).
