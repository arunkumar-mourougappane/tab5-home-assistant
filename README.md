# tab5-home-assistant

**Gundam Tab**: a Home Assistant wall panel for the M5Stack Tab5 (ESP32-P4, 1280x720 touch display), built with
PlatformIO and the Arduino framework on the pioarduino platform, with the UI in LVGL 9.6. A personal project, GPL-3.0.
(G.U.N.D.A.M.: General Unified Network for Domotics & Automated Management.)

**Status: a work in progress, in daily use.** The panel that runs on the wall is `env:panel`. Per-milestone status and
the list of what has not been verified are in [docs/design/05-implementation-map.md](docs/design/05-implementation-map.md).

## What it does

- A card per room, with a quick switch for all the lamps and plugs of the room; the rest of the card opens the room.
- Control sheets for climate, lights, media, humidifier, purifier and vacuum. Plugs and fans also act on a tap.
- A clock screen as screensaver (time, date, weather), alerts and banners for doors and lost connections.
- A Settings sheet: Display, Setup (set up again, setup from a computer behind a PIN, erase everything), About, Devices (show or hide).
- A start-up screen that says what is wrong when Wi-Fi or Home Assistant cannot be reached.
- Set up from a phone: the panel starts its own Wi-Fi network and a setup page, so no credentials are compiled in.
  Step by step, with pictures: **[docs/setup.md](docs/setup.md)**.

The design is registry-driven: connect to Home Assistant, pick what to show, build the UI from that selection.
Provisioning is done from a phone or a computer; the panel itself can hide and show devices but not add new ones.

## Quick start

You need [PlatformIO](https://platformio.org/) (CLI or the VS Code extension). The first build downloads the pinned
pioarduino platform and the libraries.

```sh
pio run -e panel -t upload     # build and flash the panel (no secrets in the binary)
pio device monitor -b 115200   # serial log
```

Then join the panel's Wi-Fi network from a phone and follow the setup page: [docs/setup.md](docs/setup.md).
Only one program can hold the serial port, so stop the monitor before flashing. Add `--port <device>` to either command if
more than one serial device is attached.

## Firmware environments

Run `pio run -e <env>` (add `-t upload` to flash) from the repo root. The default environment is `tab5`.

| Environment | What it is |
|---|---|
| `panel` | **The panel on the wall.** Configured from a phone after flashing; its files on the board are prefixed `p.`. Source: `live/home_main.cpp`. |
| `prod` | `panel` with serial logging switched off, for a panel that stays on the wall. |
| `live_home` | The same application with Wi-Fi and the token taken from `.env` (see below), for development. `live_home_selftest` walks rooms, sheets, a Wi-Fi drop and the clock by itself and sends nothing; `live_home_clock` starts on the clock screen. |
| `gallery` | On-device LVGL test bench: 10 device control sheets, asset checks, fps and heap logs over serial. Not connected to Home Assistant. The widget toolkit and sheets it holds are what the panel reuses. |
| `thermo_selftest`, `thermo_shots` | The thermostat sheet on made-up data. The first runs a scripted check (about 2 minutes, sends nothing); the second sends screen dumps over serial. |
| `live`, `live_lamp` | One sheet on one live entity (the first `climate.*`, the first dimmable light), with `live_selftest` and `live_lamp_selftest` as scripted variants. `live_perf` is the frame-time benchmark ([docs/design/06-performance.md](docs/design/06-performance.md)). |
| `setuptest`, `storetest` | The setup flow alone (access point, page; add `-DSETUP_SHOTS` to send its three panel screens over serial as pictures), and a flash-storage check (writes only `profile.a` and `profile.b`). |
| `probe`, `camtest` | Spikes: the Home Assistant WebSocket and registries (prints numbers, no UI), and the camera with QR decoding. The panel's scan screen is `live/scan_token.h`, same decoder. |
| `tab5` | The legacy hard-coded dashboard (`src/`) that polls the REST API. Superseded by `panel`; nothing in `gallery/`, `live/`, `probe/` or `lib/` is linked into it. |
| `native` | Host unit tests (Unity), no board needed: `pio test -e native`. |

Serial output is 115200 baud for every firmware. The log lines print counts, heap and timings, never entity names, room
names, hosts or tokens. What each prefix means is in [docs/design/05-implementation-map.md](docs/design/05-implementation-map.md) section 5.

## Development builds and credentials

`panel` and `prod` need no credentials. The development builds (`live_home` and the spikes) read them from a gitignored `.env`
at the repo root. Copy `.env.example` and fill it in:

| Variable | Meaning |
|---|---|
| `HOMEASSISTANT_URL` | Base URL of your Home Assistant instance, in the form shown in `.env.example` |
| `HOMEASSISTANT_API_KEY` | A long-lived access token from your Home Assistant profile page |
| `WIFI_SSID` | Wi-Fi network name |
| `WIFI_PASSWORD` | Wi-Fi password |

`extra_script.py` runs before every device build and turns `.env` into `include/secrets.h` (gitignored). It also writes
`include/build_info.h` (git revision, date, "local changes"), shown on the About tab. If `HOMEASSISTANT_URL`,
`HOMEASSISTANT_API_KEY` or `WIFI_SSID` is missing it prints a warning and the firmware builds but cannot connect.
`env:native` does not use credentials.

- `live_home` keeps its profile in two files on the board's flash (`profile.a`, `profile.b`). To rebuild it from Home Assistant
  once, add `-DREPROVISION` to `build_flags`: the next boot ignores the saved profile and saves a new one.
- `-DPANEL_START=\"clock\"` overrides the saved start screen (that is what `live_home_clock` does).
- The start-up screen can show a picture behind its text. The picture is not in the repository: `tools/make_boot_art.py <png>`
  turns a line-art PNG into `live/boot_art.h` (gitignored). Without that file the screen is plain.

## Repository layout

```text
src/            legacy dashboard (env:tab5)
include/        config.h, ha.h, ui.h (legacy); lv_conf.h (LVGL config); branding.h (name, version, licence);
                secrets.h and build_info.h are generated and gitignored
gallery/        LVGL test bench (env:gallery) and the UI the panel reuses: display and touch glue, widget toolkit,
                the control sheets, the home screen, the clock screen, the About page's start-up sequence
live/           firmware on live data: home_main.cpp (panel, live_home), the start-up screen, setup mode, scan_token.h,
                provision.h (builds the first profile from the registries)
lib/hacore/     pure C++ (ArduinoJson only), host-tested: capability rules, registry parsing, device suggestions, profile
                JSON and storage, thermostat setpoint rules, WebSocket frame codec, state store, connection state machine,
                and the views that turn an entity into what the screen shows
lib/hows/       Arduino WebSocket client and the core-0 task that runs the Home Assistant session; the setup server
lib/zxing/      ZXing-cpp, the QR decoder (Apache-2.0, keeps its own licence)
probe/, camtest/   spike firmware
test/           Unity suites for env:native (they cover lib/hacore; lib/hows is Arduino-only and has no host tests)
assets/         generated LVGL fonts and icons (C sources, do not edit by hand) and the setup page's source (assets/web/)
tools/          asset generators (tools/assets/), the setup page embedder, the boot-art generator
docs/           design documents (docs/design/), setup guide (docs/setup.md)
mockups/        copies of the design mockups (Claude artifacts), with an index
extra_script.py .env to include/secrets.h
platformio.ini  the environments
```

Regenerating `assets/` needs the Inter font files and the tools in `tools/assets/`; the font pipeline is in
[docs/design/04-fonts.md](docs/design/04-fonts.md). The generated sources are committed, so you only need the tools to change fonts or icons.

## Docs

| Doc | Covers |
|---|---|
| [docs/setup.md](docs/setup.md) | Setting up a panel: flash, join its Wi-Fi, the setup page, what you see on the panel |
| [01-research.md](docs/design/01-research.md) | Research and what was verified against a live Home Assistant instance |
| [02-architecture.md](docs/design/02-architecture.md) | Protocols, data model, profile format, firmware modules, milestones |
| [03-ux-spec.md](docs/design/03-ux-spec.md) | Provisioning flow, dashboard layout, components, motion, accessibility |
| [04-fonts.md](docs/design/04-fonts.md) | Fonts, type scale and the font pipeline |
| [05-implementation-map.md](docs/design/05-implementation-map.md) | What exists today, layers, measured baselines, what is not verified |
| [06-performance.md](docs/design/06-performance.md) | Every memory and speed optimization, the reason for each, measurements, rejected experiments |
| [07-provisioning.md](docs/design/07-provisioning.md) | Provisioning in detail: access point, setup page, start-up screen, Settings, About |
| [mockups/](mockups/README.md) | The design mockups, with an index |

The roadmap (milestones M0 to M6; M7, the About page, is in [07-provisioning.md](docs/design/07-provisioning.md)) is in section 6 of
[02-architecture.md](docs/design/02-architecture.md#6-milestones); current status per milestone is in section 1 of
[05-implementation-map.md](docs/design/05-implementation-map.md).

## License

GPL-3.0. See [LICENSE](LICENSE).
