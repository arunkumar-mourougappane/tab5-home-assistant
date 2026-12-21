# 05 · Implementation map

Where the project is, what lives where, and how the pieces connect. [02-architecture.md](02-architecture.md)
says what the firmware should become; this file says what exists today, with the evidence, and
what the next piece is. Update it when a milestone moves.

## 1. Status

| Milestone ([02 §6](02-architecture.md)) | State | Evidence |
|---|---|---|
| M0 · LVGL spike, FPS, toolkit decision | **Done** | LVGL 9.6 on Arduino measured on the Tab5; numbers in §6. Decision: stay on Arduino, no PPA needed. |
| Asset pipeline (not a milestone, M0 prerequisite) | **Done** | 12 text fonts + 2 clock fonts + 111 icon images generated and checked on the device. |
| Device control sheets (part of M4 UI) | **Prototype done** | 10 sheets in `gallery/`, audited for touch size and contrast on the device. No Home Assistant wiring. |
| M1 · WebSocket client, auth, registry dump | Not started | |
| M2 · Profile, registry joins, capability rules (host-testable) | **Host-side done** (`lib/hacore`: capability rules, setpoint logic, registry parsing and joins, device suggestions, profile JSON) | §4 is the rule table. Not yet used by the firmware: `env:tab5` is still the old dashboard, and the websocket client that feeds it (M1) is not written. |
| M3 · Provisioning UI | Not started | Mockup only. |
| M4 · Dashboard on live state | Not started | Gallery toolkit is the starting point. |
| M5, M6 | Not started | |

The shipping firmware (`env:tab5`, `src/`) is still the old hard-coded REST-polling dashboard.
Nothing in `gallery/` or `lib/` is linked into it yet.

## 2. Repository map

```
docs/design/            01 research · 02 architecture · 03 UX spec · 04 fonts · 05 this file
platformio.ini          env:tab5 (old dashboard)  env:gallery (LVGL gallery)  env:native (host tests)
extra_script.py         .env -> include/secrets.h at build time (gitignored; secrets never in git)

src/                    LEGACY dashboard: ha.cpp (REST poll), ui.cpp (M5GFX), main.cpp. Replaced at M4.
include/                config.h, ha.h, ui.h (legacy) · lv_conf.h (LVGL config, used by gallery)

assets/                 GENERATED, do not edit. Rebuild with tools/assets.
  fonts/                Inter bitmap fonts (tabular digits) + 210 px clock fonts, ~9 MB of C
  icons/                111 A8 alpha images + name/size lookup table

tools/assets/           bake_fonts.py (tabular digits) · build_fonts.py · build_icons.js · icons.json

gallery/                On-device test bench, builds as env:gallery. Not the product.
  lv_port.*             LVGL <-> M5GFX display and touch glue, frame counters
  ui.*                  Widget toolkit the real UI will reuse (see §3)
  sheets.*              10 device control sheets built from ui.*, scripted drivers, [sheet]/[a11y] logs
  scenes.*              Asset checks, motion variants, scene list
  main.cpp              Runner: cycles scenes, logs fps / heap over serial

lib/hacore/             Pure C++, no Arduino. Done: capability rules (§4), sheet and tab selection, thermostat
                        setpoint rules (the gallery calls these), registry parsing and joins (room, name, group),
                        device suggestions (hide and duplicate rules), profile JSON with repair and round-trip.
test/test_hacore/       Unity: capability rules and setpoints (24 cases)
test/test_profile/      Unity: registry, suggestions, profile (24 cases). `pio test -e native` runs both
```

Status words: **legacy** is replaced later, **generated** is rebuilt by a tool, **gallery** is a bench
that stays after M4 as the regression harness for the toolkit.

## 3. Layers and dependencies

One direction, as in [02](02-architecture.md): net, then HA client, then model and profile, then UI.
The UI never touches the network.

```
                 ┌──────────────────────────── UI (LVGL, core 1) ─────────────────────────────┐
                 │  dashboard / provisioning screens                                           │
                 │       │ builds from                                                         │
                 │  gallery/ui.*  toolkit ─ ui_group ─ ui_slider/ui_lslider ─ switch/stepper/bar rows
                 │       │                  sheet_new/open/close ─ ui_audit ─ ui_contrast      │
                 │  assets/ fonts + icons          lv_port (flush, touch)                      │
                 └───────────────▲─────────────────────────────────────┬──────────────────────┘
                   entity changed│                          intents     │ (queue)
                 ┌───────────────┴──────────┐              ┌───────────▼──────────────────────┐
                 │ model / profile (hacore) │              │ HA client (WebSocket, core 0)    │
                 │ capability rules, joins  │◀── diffs ────│ auth, subscribe_entities,        │
                 │ profile.json (LittleFS)  │              │ call_service, reconnect          │
                 └──────────────────────────┘              └──────────────────────────────────┘
```

Toolkit components and the sheets that use them (so a change is checked against every user):

| Component (`gallery/ui.h`) | What it is | Used by |
|---|---|---|
| `sheet_new` / `sheet_open` / `sheet_close` | Frame: header, status, tabs, close, scrim | all 10 sheets |
| `ui_group` | Segments, chips, cards, scrolling rows (one component, `GroupSpec` picks the look) | tabs, modes, fan, effects, scenes, rooms, suction, sources, setpoint rows |
| `ui_lslider` / `ui_strip` | Labelled slider, gradient tracks (kelvin, hue, saturation) | lamp, group, humidifier, vacuum, thermostat settings, media |
| `ui_switch_row` | Whole-row switch (80 px target) | thermostat, humidifier, purifier, vacuum, plug |
| `ui_stepper_row`, `ui_bar_row` | Offsets; filter and consumable bars | thermostat, humidifier, vacuum, door |
| `ui_button` / `ui_button_set` | Primary/secondary button with pressed state | every sheet |
| `ui_audit`, `ui_contrast` | Touch-target walk (≥ 72 px) and WCAG contrast | `[a11y]` log, asset checks |

Settings tabs are data: `sheets.cpp` `Row` specs (switch, stepper, slider, bar, segment) feed one
layout routine, so the thermostat, humidifier and vacuum Settings tabs share code.

## 4. Capability map: entity attributes to UI to Home Assistant call

The UI is built from what the entity reports at runtime. `lib/hacore` turns attributes into a
`SheetSpec` (which tabs, which controls, which ranges). Observed on the live instance (read-only
survey, 2026.6.3); service names are from the mockup mapping and must be confirmed when wiring M4.

| Domain | Attribute that decides | UI | Call |
|---|---|---|---|
| light | `supported_color_modes` has `color_temp` | White tab: slider from `min/max_color_temp_kelvin` | `light.turn_on` `color_temp_kelvin` |
| light | `supported_color_modes` has `xy`/`hs` | Colour tab: hue and saturation strips | `light.turn_on` `hs_color` |
| light | `effect_list` non-empty | Effects tab (13 on the Hue bulbs) | `light.turn_on` `effect` |
| light | on/off only | Status sheet | `light.turn_on/off` |
| climate | `supported_features` has `TARGET_TEMPERATURE` | One handle | `climate.set_temperature` `temperature` |
| climate | `supported_features` has `TARGET_TEMPERATURE_RANGE` (Sensi reports it **only in Auto**) | Two handles, ≥ 2 °F apart | `climate.set_temperature` `target_temp_low` + `target_temp_high`, one call after release |
| climate | `hvac_modes`, `fan_modes`, `min_temp`/`max_temp` | Mode cards, fan segment, dial scale (read per mode: Sensi gives 45 to 80 in Heat/Cool and 45 to 99 in Auto) | `set_hvac_mode`, `set_fan_mode` |
| humidifier | `min/max_humidity`, `available_modes` | Target slider, mode cards | `humidifier.set_humidity`, `set_mode` |
| fan | `percentage_step`, `preset_modes` | Speed buttons, mode segment | `fan.set_percentage`, `set_preset_mode` |
| vacuum | `supported_features`, `fan_speed_list` | Controls, suction chips | `vacuum.start/pause/return_to_base/locate/set_fan_speed` |
| vacuum | area mapping (only 3 of 6 rooms linked) | Rooms tab: unlinked rooms disabled | `vacuum.clean_area` `cleaning_area_id` |
| media_player | feature bits: seek, volume_set vs volume step, power, shuffle, select_source | Adaptive controls | `media_player.*` |
| binary_sensor | `device_class` door | Read-only status | none |

Sibling entities of one device (the humidifier's mist level, night light, child lock, filter life)
come from the entity registry joined by `device_id`. That join is M1/M2 work.

## 5. Build, flash, measure

```
pio run -e gallery -t upload       # flash the LVGL gallery to the Tab5
~/.platformio/penv/bin/python cap.py /dev/cu.usbmodem2101 100 run.log   # capture serial (kept outside the repo)
pio test -e native                 # host tests for lib/hacore (no board needed)
pio run -e tab5                    # legacy dashboard
```

Serial lines the gallery prints, and what they mean:

| Prefix | Content |
|---|---|
| `[check]` | Asset checks: glyph coverage, tabular digits, icon headers, 21 contrast pairs, pressed state, thermostat rules. `SUMMARY PASS` or the failures. |
| `[a11y]` | Per sheet: clickable objects under 72 px. |
| `[sheet]` | Per sheet: build µs, object count, heap deltas; `open` and `drive` fps. |
| `[scene]` | Per scene: frames, fps, refresh and flush ms, dirty-area %, `max_loop_gap`. |

## 6. Measured baselines (Tab5, ESP32-P4, ST7121 panel, LVGL 9.6.1 partial mode)

| Measure | Value |
|---|---|
| Display flush, landscape | 28 MB/s, about 66 ms for a full frame (PSRAM memcpy alone is 73 MB/s) |
| Draw buffers | two 1280×72 RGB565 strips in internal RAM; about 167 KB internal heap free after them; about 31 MB PSRAM free |
| Firmware size (gallery) | 2.63 MB of the 6.55 MB app partition |
| Idle | about 97 fps (perf overlay only) |
| Sheet drive (sliders, tabs, switches) | 78 to 100 fps; a tab switch is one frame of about 70 to 85 ms |
| Sheet open | 8 fps with a fading scrim (repaints the screen); 30 to 50 fps with a static scrim and a 220 ms slide (default) |
| Heaviest sheet (vacuum) | 160 objects, 66 ms to build, 56 KB internal heap |
| Rules of thumb | Full-screen motion is capped near 9 to 10 fps; blurred shadows halve fps; software rotation is very slow; flat tint plus stripe beats glow |

M0's decision: **LVGL on Arduino, no PPA.** Revisit only if a screen the design needs cannot hold
30 fps with the rules above.

## 7. Not verified yet

- **Real touch on the thermostat dial** (`touches=0` in every capture): the angle-to-temperature
  handler has only been driven by script.
- **How the panel looks.** Everything visual has been checked by metrics, a browser mockup and
  your reports, not by me. 22 px text legibility at the real viewing distance is open.
- **Service names and the Sensi minimum gap** (the thermostat runs 72/74, so 2 °F is accepted; the
  smaller limit is untested).
- **Scene-to-room mapping:** now read from the registry (scene entities sit on the Hue room device,
  which has the area). Checked against the live snapshot (32 scenes), not against rooms edited later.
- **Auto-mode ranges:** HA reports 45 to 99 in Auto; whether the device really accepts above 80 is unknown.
- M1 questions from [02 §7](02-architecture.md): `esp_websocket_client` availability, the C6 Wi-Fi
  SDIO issues, token storage.

### `lib/hacore` limits (M2)

Checked by running the parsers over a live registry snapshot (219 entities, 55 devices, 6 areas, 222 states):
every payload parses, 67 of 69 candidates are offered, 2 are hidden as duplicates, and the profile round-trips.
Not done:

- **Area icons** are copied as the raw HA name (`mdi:sofa`). Mapping them to the generated icon set is UI work.
- **Unknown profile fields** are kept at the top level only. Extra fields inside `panel`, `ha` or an entity are dropped on save.
- **States without a registry entry** (no unique id) are not offered, because they have no room or device.
- **Switch entities** are not tiles. Same-device siblings for the Settings tab (`Extras.siblings`) are not computed yet.
- **Duplicates** are detected by name across integrations. A TV that exposes three players keeps the one with the most
  features and takes a room from a duplicate; whether that is the one you want to control is a UI choice not yet offered.
- **No websocket client yet.** Registry payloads are tested from saved JSON, not fetched by the firmware.
