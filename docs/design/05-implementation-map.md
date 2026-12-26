# 05 · Implementation map

Where the project is, what lives where, and how the pieces connect. [02-architecture.md](02-architecture.md)
says what the firmware should become; this file says what exists today, with the evidence, and
what the next piece is. Update it when a milestone moves. Last brought up to date on 2026-12-22 (after `7f079cd`).

## 1. Status

| Milestone ([02 §6](02-architecture.md)) | State | Evidence |
|---|---|---|
| M0 · LVGL spike, FPS, toolkit decision | **Done** | LVGL 9.6 on Arduino measured on the Tab5; numbers in §6. Decision: stay on Arduino, no PPA needed. (Later the flush was moved to the PPA after all, because the flush was the limit: [06-performance.md](06-performance.md).) |
| Asset pipeline (not a milestone, M0 prerequisite) | **Done** | 12 text fonts + 2 clock fonts + 111 icon images generated and checked on the device. |
| Device control sheets (part of M4 UI) | **Prototype done** | 10 sheets in `gallery/`, audited for touch size and contrast on the device. No Home Assistant wiring. |
| M1 · WebSocket client, auth, registry dump | **Spike done** (`env:probe`) | Wi-Fi, WebSocket, auth, the three registries, `get_states`, `subscribe_entities` all work on the device with the real instance. The state store and the reconnecting session (`HaSession`: backoff, keepalive, re-auth, resubscribe) are done and ran on the device, including a cut socket and 8 s without Wi-Fi. The core-0 task (`HaClient`) that runs it with a thread-safe read API is done and ran on the device. Wiring it into the real UI is done (M4). Still to do: token refresh (OAuth) and wss (M6). |
| M2 · Profile, registry joins, capability rules (host-testable) | **Done** (`lib/hacore`: capability rules, setpoint logic, registry parsing and joins, device suggestions, profile JSON, two-slot profile store, tile, climate, light, media and weather views) | §4 is the rule table. Used by `env:live_home` and `env:panel`. `env:tab5` does not use it. The setup side (request validation, device list and selection, commit, the two-slot configuration store, PIN access for setup from a computer) is in `lib/hacore` too and is described in [07-provisioning.md](07-provisioning.md). |
| M3 · Provisioning | **Mostly done** (`env:panel`; `env:setuptest` for the setup flow alone) | A panel with no saved configuration starts its own Wi-Fi network and a page ([07-provisioning.md](07-provisioning.md)): join the home Wi-Fi, test Home Assistant (token typed, pasted or read from a QR screenshot), choose devices, name it, save, restart into the home screen, with no `.env` in the binary. A start-up screen with failure cards (no Wi-Fi, no answer, token refused) and a Set up again way back; Settings has Set up again and a switch for setup from a computer on the home network behind a PIN. Host tests cover the logic (268 cases in the whole suite). Run on the panel and by a phone: the setup flow, the start-up screen and its three cards (forced with debug flags), Set up again, the LAN switch and the page's PIN screen. Not done: LVGL versions of the setup screens (they are plain M5GFX). What was not checked is in §7 and in 07 §7. | The refused-token card has a **Scan new token** button: the front camera reads the token's QR code (ZXing-cpp in `lib/zxing`), Home Assistant checks it, only the token is saved, the panel restarts (`live/scan_token.h`, 2026-12-24; 07 section 9). Not built: a Settings entry for it.
| M4 · Dashboard on live state | **Started** (`env:live_home`; single sheets in `env:live`, `env:live_lamp`) | Home screen on the saved profile: a card per room, a modal per room with its tiles in Room, Devices and Scenes groups, and six live sheets (thermostat, lamp, media, humidifier, purifier, vacuum) that open over it. A clock screen (time, date, weather, today's high and low; the time from the board's RTC at boot) is the screensaver and an optional start screen. A Settings sheet has a Display tab (start screen, dim timeout, brightness) and a Setup tab (the switch for setup from a computer, Set up again). A top ribbon of symbols shows Home Assistant, Wi-Fi strength and battery, with a details card. Self-test on the device: rooms and sheets open and close without a leak, a 10 s Wi-Fi drop recovers (§6). Fingers have touched the thermostat mode chips, every lamp control (17 commands, none rejected) and the room cards and modals you photographed; the rest is in §7. Plug and door have no live sheet on purpose (a tap toggles a plug; a door sensor is read-only, so a sheet would repeat the tile); their mocks stay in the gallery. Provisioning is M3 above. Tile motion (equaliser, fan spin, vacuum ring) belongs to M5 and is not built. |
| M5 · Motion, ambient mode, offline handling, alerts ([02 §6](02-architecture.md)) | **Started** | Tile motion is built (2026-12-23): an equaliser while media is playing, a fan icon that turns (0.7 to 2.6 s a turn by speed), a ring while a vacuum cleans; a Motion setting (Full, Reduced) on the Settings Display tab that `panel.motion` now carries; the clock screen pauses it. `hacore::tile_state` decides what moves (host-tested), `gallery/home.cpp` draws it from one 30 fps timer; cost in [06-performance.md](06-performance.md) 6.2. Offline handling is partly there from M4 (the veil, "Not sent: no connection", reconnect recovery). The room cards show three bars while any device in the room is playing media, a turning fan while a fan there is on and a ring while a vacuum there is cleaning (same Reduced and clock-screen rules). Alerts are started: a coral banner for 7 s when a door or window goes from closed to open (`hacore::alert_for`, host-tested; `gallery/banner.*`). Tile colours cross-fade in 350 ms and a lit light tints its tile with its own colour (see the notes below). Pressed controls shrink to 97% (see the notes below). Not built: door-open reminders, a "connection back" banner, and any other event. A lost link raises one amber banner (see the notes below). |
| M6 · Hardening | **Started** | Factory reset is built (2026-12-23, see §7 entries below). Token refresh does not apply (the panel uses a long-lived token that Home Assistant does not expire; a refused one already gets a start-up card and a way back). Not started: OTA, the 24 h soak (scheduled for a later night). |

The default build (`env:tab5`, `src/`) is still the old hard-coded REST-polling dashboard.
Nothing in `gallery/`, `live/` or `lib/` is linked into it. The replacement is `env:panel` (the
build running on the wall panel): it keeps Wi-Fi and the Home Assistant token on the board's flash,
saved by the setup page, and has no `.env` secrets in the binary. `env:live_home` is the same
application with the Wi-Fi and token from `.env` (`-DDEV_SECRETS`) for development; it builds a
first profile from Home Assistant when none is saved (`live/provision.h`). Files of `env:panel` are
prefixed `p.` (`-DSTORE_PREFIX`); drop the prefix when `env:panel` replaces `env:live_home`.

### To do

- **One device, several entities** (a TV exposed as Cast, Android TV Remote and DLNA players): group them by kind, name and room, give each
  role (power, volume, transport, now playing) to the member that does it best, and show one tile. Today the panel keeps one player and
  hides the rest, and the kept one can be the wrong one for power. Design in [08-device-groups.md](08-device-groups.md); not built.
  A scan of the owner's instance on 2026-12-25 found one such group in 40 panel-relevant entities, so the interim tie-break fix
  (08 §4, step 1) is the first small step.
- **Reconnect heap (answered 2026-12-25): the Wi-Fi driver's receive buffers, now placed in PSRAM.** In the 24 h soak the internal free memory and
  its largest block stepped down at Home Assistant outages and never recovered (a few KB). A 3 h run with 12 real outages (restart, 60 s and
  180 s stops, restart with the clock screen dimmed) did the same: free 224 to 214 KB and the largest block 101 to 81 KB, in three steps
  (cycles 0, 2 and 7), none between outages. A ledger of the internal-RAM blocks (`gallery/heap_ledger.cpp`, `env:ledger`, driven by
  `tools/longrun/longrun.py`) tied every step to one thing: the two SDIO receive buffers of `esp_hosted` 2.12.13, which grow to the largest
  read and are not freed while the driver runs. Alerts, Settings, the clock screen and the connection code left nothing behind, and 43 failed
  connects and 25 reconnects in `env:connheap` cost nothing per iteration. The earlier guess that the first alert banner caused the step was
  wrong: LVGL is in PSRAM. The Arduino libraries build the driver with `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM` off, so
  `gallery/hosted_psram.cpp` wraps `heap_caps_aligned_alloc` and serves that one request shape from DMA-capable PSRAM (internal RAM if PSRAM
  has no room). Measured: free 232 KB and largest block 125 to 127 KB at boot (224 and 101 before); four cycles, one of each outage kind,
  left both unchanged, and a buffer that grew did so in PSRAM (16,384 to 23,552 bytes). **Not done:** a 24 h soak on the final build; the
  lowest-ever figure dipped 6 KB once in a dimmed restart (a transient, untraced); the driver's own ceiling for a buffer is unknown.
  Seen on the way, not a leak: `WsClient::connect` returns on "closed during handshake" without `tcp.stop()`, unlike its other exits.

## 2. Repository map

```
docs/design/            01 research · 02 architecture · 03 UX spec · 04 fonts · 05 this file · 06 performance · 07 provisioning
platformio.ini          env:tab5 (old dashboard)  env:gallery (LVGL gallery)  env:native (host tests)  env:probe (M1 spike)  env:live (thermostat on live data)
                        env:live_lamp  env:live_home  env:live_home_selftest  env:live_home_clock  env:live_perf (forced-redraw timings)
                        env:panel (the build on the wall panel, setup page, no secrets)  env:setuptest (setup flow alone)  env:storetest (stores on flash)
extra_script.py         .env -> include/secrets.h at build time (gitignored; secrets never in git)

src/                    LEGACY dashboard: ha.cpp (REST poll), ui.cpp (M5GFX), main.cpp. Replaced at M4.
include/                config.h, ha.h, ui.h (legacy) · lv_conf.h (LVGL config, used by gallery)

assets/web/             setup.html (the setup page, hand-written) and vendor/jsQR.js (QR decoder, vendored). tools/embed_page.py turns setup.html into
                        lib/hows/src/setup_page.h (`--check` fails if they differ).
assets/                 GENERATED, do not edit. Rebuild with tools/assets.
  fonts/                Inter bitmap fonts (tabular digits) + 210 px clock fonts, ~9 MB of C
  icons/                111 A8 alpha images + name/size lookup table

tools/assets/           bake_fonts.py (tabular digits) · build_fonts.py · build_icons.js · icons.json

gallery/                On-device test bench, builds as env:gallery. Not the product.
  lv_port.*             LVGL <-> M5GFX display and touch glue, frame counters; the flush task (FLUSH_TASK)
  lv_alloc.cpp          LVGL's allocator on PSRAM (LVGL_PSRAM)
  new_alloc.cpp         C++ new/delete on PSRAM (NEW_PSRAM); lib/hacore/src/json_alloc.h does the same for the JSON documents (JSON_PSRAM)
  fast_flush.*          Strip into the panel's frame buffer: CPU copy or PPA rotation (FAST_FLUSH, FAST_PPA), checked against M5GFX
  prof.cpp              Per-function render time behind LVGL's profiler macros (LVGL_PROFILE; hooks in include/lv_prof.h)
  ui.*                  Widget toolkit the real UI reuses (see §3), including sheet_tall, sheet_destroy and pinned sheets
  sheets.*              10 device control sheets built from ui.*, scripted drivers, [sheet]/[a11y] logs;
                        live drivers for the thermostat, lamp and media sheets (ThermoHooks, LampHooks, MediaHooks)
  home.*                Home screen: room cards, the room modal (Room / Devices / Scenes), the status ribbon and its details card, offline veil,
                        the Settings sheet (Display tab; Setup tab with the LAN switch card and Set up again; SettingsHooks, LanInfo)
  clock.*               Clock screen on lv_layer_top(): time, date, weather row; drifts to avoid burn-in; a touch wakes it and is swallowed
                        (-DCLOCK_CACHE=1|2, off: the time label cached as an image, measured, not worth it: 06-performance §6.1)
  scenes.*              Asset checks, motion variants, scene list
  main.cpp              Runner: cycles scenes, logs fps / heap over serial

lib/hacore/             Pure C++, no Arduino. Done: capability rules (§4), sheet and tab selection, thermostat
                        setpoint rules (the gallery calls these), registry parsing and joins (room, name, group),
                        device suggestions (hide and duplicate rules), profile JSON with repair and round-trip
                        (panel: name, start screen, motion, dim_after_s, brightness, weather entity).
                        wsframe: WebSocket frame decoder and encoder (no socket), any split of the byte stream.
                        state_store: applies `subscribe_entities` snapshots, diffs and removals; capabilities on demand.
                        ha_session: connection state machine over a HaLink (Wi-Fi, socket, clock injected); backoff, keepalive, service calls.
                        url: base-URL parser (scheme, host, IPv6, port).
                        profile_store: two-slot save (profile.a / profile.b, generation, CRC, read-back) over a `Storage` interface (LittleFS on the board, a fake in the tests).
                        tile_view, media_view, weather_view: entity to what the screen shows, and controls to service calls.
                        Setup (07-provisioning.md): slot_store (the two-slot store shared by profile and configuration), device_config (saved Wi-Fi and
                        Home Assistant details), setup_api (request parsing and validation), setup_flow (routes, modes, status), device_list and selection
                        (what the page offers and what it may pick), commit (save the configuration and the profile; keep the layout), lan_auth (PIN,
                        sessions, lock-out, 10-minute window).
lib/hows/               Arduino only: WebSocket client over a `Client` (handshake, accept-key check, ping reply),
                        built on hacore's frame codec. No per-frame size limit. `ha_link.h` joins it to HaSession.
                        `ha_client.*`: the FreeRTOS task on core 0 that runs socket and session, with a mutex-guarded
                        read API for the UI task (status, version, take_changes, read, call_service).
                        `setup_server.*`: access point, wildcard DNS and the web server for setup mode, and the LAN variant (`begin_lan`); `setup_page.h` is the
                        embedded page; `ha_fetch.*` reads the registries over a plain connection; `fs_storage.h` is the LittleFS `Storage`; `qr_decoder.h` serves /qr.js.
probe/                  M1 spike firmware, builds as env:probe: Wi-Fi, auth, registries, suggestions, subscribe.
                        store_test.cpp builds as env:storetest: the profile store on the board's flash.
live/                   env:live: Wi-Fi, finds a climate entity, HaClient, the gallery's thermostat sheet in live mode.
                        hacore/climate_view maps a climate entity to the sheet's values and the sheet's controls to service calls.
                        lamp_main.cpp (env:live_lamp) does the same for a light.
                        home_main.cpp (env:live_home): boot (Wi-Fi, SNTP, profile load or provision), HaClient on the profile's ids,
                        the home screen, tap handling (tile_tap), idle and dim, the clock screen, and the once-a-second link and battery push to the ribbon.
                        provision.h builds the first profile; common.h has find_entity, wifi_up, status_text.
                        boot_screen.h: the start-up screen (animation task, check rows, failure cards); setup_mode.h: setup mode and its panel screens;
                        lan_mode.h: setup from a computer on the home network; screen_dump.h: a screen as hex over serial, for checking layouts;
                        setup_main.cpp (env:setuptest).
test/test_hacore/       Unity: capability rules and setpoints (26 cases)
test/test_climate/      Unity: climate entity to sheet values, and sheet controls to service calls (12 cases)
test/test_light/        Unity: light entity to lamp sheet values and back (13 cases)
test/test_store/        Unity: profile save and load, power loss and damage at every step (13 cases)
test/test_profile/      Unity: registry, suggestions, profile (27 cases)
test/test_ws/           Unity: frame codec (14 cases)
test/test_state/        Unity: state store, diff apply, attribute filter (16 cases)
test/test_session/      Unity: connection state machine on a scripted link and virtual clock (29 cases)
test/test_media/        Unity: media player entity to sheet values, and sheet controls to service calls (6 cases)
test/test_weather/      Unity: weather entity to the clock screen's values, unit handling (5 cases)
test/test_ctl/          Unity: humidifier, purifier and vacuum controls, values and service calls (7 cases)
test/test_tile/         Unity: entity to tile (kind, on, text, sheet or toggle) (7 cases)
test/test_url/          Unity: base-URL parser (8 cases)
test/test_device_config/ Unity: saved Wi-Fi and Home Assistant details (12 cases)
test/test_setup/        Unity: setup request validation (13 cases)
test/test_setup_flow/   Unity: setup routes, modes and status (23 cases)
test/test_commit/       Unity: device list, selection, commit, keep layout, power cuts (21 cases)
test/test_lan_auth/     Unity: PIN, sessions, lock-out, window, and that the page words every sign-in code (16 cases)
                        `pio test -e native` runs all eighteen suites, 268 cases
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
| `sheet_new` / `sheet_open` / `sheet_close` | Frame: header, status, tabs, close, scrim. `sheet_tall` makes a 624 px modal (scrim from y 88, so the ribbon stays visible); `sheet_destroy` and `Sheet.on_closed` free a live sheet after its close animation; `sheet_pin` marks a sheet that is the whole app (no close button, not freed) | all 10 sheets; the room modal; live sheets over the home screen |
| `ui_group` | Segments, chips, cards, scrolling rows (one component, `GroupSpec` picks the look; `fade` adds a tappable page arrow to a scrolling row) | tabs, modes, fan, effects, scenes, rooms, suction, sources, setpoint rows |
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
| humidifier | `min/max_humidity`, `available_modes` | Live sheet (`ctl_view`): power, target slider within the entity's range, mode chips; the sub line adds the current humidity | `humidifier.turn_on/off`, `set_humidity`, `set_mode` |
| fan | `percentage_step`, `preset_modes` | Live sheet: power, speed slider (lowest value = one step), preset chips | `fan.turn_on/off`, `set_percentage`, `set_preset_mode` |
| vacuum | `supported_features`, `fan_speed_list` | Live sheet: Start, Pause, Dock and Locate buttons for the features it reports, suction chips; the sub line has state and battery. Button presses are not verified against the state | `vacuum.start/pause/return_to_base/locate/set_fan_speed` |
| weather (forecast) | `weather/subscribe_forecast`, `forecast_type` daily; first entry's `temperature` and `templow` | Clock screen: "Today High · Low". Subscribed after each connect; a refusal is ignored | none (a second WebSocket subscription) |
| vacuum | area mapping (only 3 of 6 rooms linked) | Rooms tab: unlinked rooms disabled | `vacuum.clean_area` `cleaning_area_id` |
| media_player | feature bits: turn on/off, play/pause, previous/next, volume set or step, mute, select_source (`Capabilities.playback`, `.track`) | Media sheet: blocks per capability. State off, standby, idle, playing, paused, buffering. Tile is lit for on, paused, playing, buffering | `media_player.turn_on/off`, `media_play`, `media_pause`, `media_previous_track`, `media_next_track`, `volume_set`, `volume_up/down`, `volume_mute`, `select_source` |
| weather | state is the condition word; attributes `temperature`, `humidity`, `temperature_unit` | Clock screen weather row: icon, temperature, condition, humidity | none (read only) |
| scene | domain | Tile in the room modal's Scenes group | `scene.turn_on` |
| binary_sensor | `device_class` door | Read-only status | none |

Sibling entities of one device (the humidifier's mist level, night light, child lock, filter life)
come from the entity registry joined by `device_id`. That join is M1/M2 work.

## 5. Build, flash, measure

```
pio run -e gallery -t upload       # flash the LVGL gallery to the Tab5
~/.platformio/penv/bin/python cap.py /dev/cu.usbmodem2101 100 run.log   # capture serial (kept outside the repo)
pio test -e native                 # host tests for lib/hacore (no board needed)
pio run -e tab5                    # legacy dashboard
pio run -e panel -t upload         # the build the wall panel runs (setup page, no .env secrets)
python3 tools/embed_page.py        # after editing assets/web/setup.html (--check to compare)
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
| Wi-Fi (probe, STA through the C6) | up in 4.6 to 6.0 s, RSSI about -50 dBm; WebSocket connect 46 ms, auth 8 ms |
| HA data (probe, real instance) | areas 1.5 KB, devices 38 KB, entities 33 KB, `get_states` 112 KB (222 states): all four fetched and parsed in 285 ms, states parse 68 ms |
| Probe memory | peak about 150 KB of internal heap and 220 KB of PSRAM while the registries are held; both are freed after the profile is built. Allocations over 4 KB go to PSRAM |
| Reconnect (probe, fault injection) | socket cut under a live session: live again in 1.2 s (1 s backoff plus handshake and snapshot); Wi-Fi off for 8 s: live 1.7 s after it returns, last states shown as stale meanwhile; internal heap the same after both (no leak seen) |
| UI reads while the client runs (probe) | one core-1 loop copies an entity with its capabilities about 800 times a second for 100 s, across three snapshots: slowest read 0.9 ms, so the lock is not felt. A read that lands inside a snapshot apply waits for it (tens of ms at most). With HA unreachable at boot the task sits in backoff and reads stay at 40 us |
| Home Assistant restart (probe) | the session reconnected on its own and the store refilled; see section 7 for what was not captured |
| Core-0 task cost | the task stack (16 KB) and its socket buffers: internal heap 348 KB free while live with 67 entities, the same after a forced reconnect and after losing Wi-Fi |
| State store memory | 67 entities cost about 53 KB of internal heap on the device. Unfiltered, with the default document growth, it was 135 KB, which would not fit beside the two display strips; fixed by keeping only the attributes the panel uses and shrinking each document |
| `subscribe_entities` | request for 67 ids is 2.3 KB; the first event is a 26 KB snapshot, applied to the store in 32 ms; later diffs are 200 to 240 bytes and apply in 0.3 to 0.4 ms; ping round trip 5 to 20 ms |
| Live thermostat (`env:live_selftest`, serial log) | boot to live with the sheet up and one entity subscribed: Wi-Fi 4.6 to 6.0 s, climate entity found in 150 to 270 ms, first applied state within the first second after `begin`; the sheet showed the thermostat's real mode, both setpoints, humidity and fan mode, and followed its current temperature going 73 to 74. Internal heap 193 KB free with the UI and the client running (36-row strips). Three no-op calls (`set_hvac_mode`, `set_temperature`, `set_fan_mode`, each to the current value) were accepted, `calls_failed` stayed 0 and the thermostat did not change |
| Live lamp (`env:live_lamp_selftest`, serial log of finger taps) | boot to live 196 KB internal heap free. Command to HA showing it, 17 finger commands: power 0.13 to 1.2 s, effects 0.2 to 0.8 s, hue/saturation 0.4 to 1.5 s, colour temperature 1.8 and 3.3 s, brightness 1.4 to 4.2 s (brightness and colour temperature figures include the finger's drag, which starts the clock). The longest, 4.2 s, is inside the 6 s hold with 1.8 s to spare. A colour set through xy drifts a few degrees after HA first reports it (129/95 became 136/100), so the sliders move slightly after an edit settles |
| Live home screen (`env:live_home`, self-test serial log, nothing sent) | Internal heap free: about 193 KB after the first screen, 120 to 136 KB idle, 79 KB with a sheet open over a room, and a low of 44 to 56 KB during a Wi-Fi reconnect (the session still recovered). After the accessibility fixes (page arrow, 32 px text) the same run showed 187 KB after the first screen, 100 to 119 KB with a room open, 70 KB with a sheet over the biggest room, and a reconnect low of 38 KB, with live again 1.8 s after Wi-Fi returned. With `STRIP_ROWS=24` (two 60 KB draw strips instead of two 90 KB) the self-test over all six sheet kinds, the clock, the status card, the settings sheet and a Wi-Fi drop had a low of 84 KB for the whole run (largest free block 45 KB), 245 KB after the first screen, 147 to 182 KB with sheets open or closed, and the normal build was live with 67 changes applied. Tiles are built only for the open room (about 7 LVGL objects and 350 B of internal heap per object; 24 tiles at most; the biggest of the 7 rooms has 16), which is what keeps the heap here. Opening and closing rooms and the lamp, thermostat and media sheets for three rounds returns the heap to the same value. A 10 s Wi-Fi drop with a sheet open over a room: live again 1.8 to 2.0 s after Wi-Fi returns. Time (SNTP) is valid about 6 s after boot; the clock screen shown and woken three times left the heap flat (117 KB), and the idle timer fired by itself at 60 s. The status card opened three times: heap flat (120 to 121 KB). Battery: `M5.Power.getBatteryLevel()` gives 0 to 100 and `isCharging()` is false once full, so the bolt shows only while charging |
| Rules of thumb | Full-screen motion is capped near 9 to 10 fps; blurred shadows halve fps; software rotation is very slow; flat tint plus stripe beats glow |

M0's decision: **LVGL on Arduino, no PPA.** Revisit only if a screen the design needs cannot hold
30 fps with the rules above. Revisited, because the flush (28 MB/s through M5GFX) was the limit: the strip is now rotated
and copied into the frame buffer by the PPA, which brought a full redraw from 145 to 183 ms down to 34 to 55 ms (see
[06-performance.md](06-performance.md)); LVGL's own PPA draw unit is still not used. The rules of thumb above are from before
that change and the software-rotation figure no longer applies to the app.

## 7. Not verified yet

- **Draw path (flush task, direct copy, PPA).** Checked: the PPA output equals M5GFX's for three random strips at every start
  (all 3 x 1280 frame buffer rows, read back from memory), the self-test over all sheets and a Wi-Fi drop passes on it, and the
  speed and the picture were confirmed on the panel by eye. Not checked: the frame rate under a finger (only forced full
  redraws are timed), runs longer than about 10 minutes, why two LVGL draw units were slower, and whether the cache that
  matters is L1 or L2 (that rendering slows with CPU traffic through the cache was tested). Details in [06-performance.md](06-performance.md) section 7.
- **Profile storage.** The profile is two files on the LittleFS partition (`profile.a`, `profile.b`, each with a generation
  counter and a CRC), not NVS: NVS in `default_16MB.csv` is 20 KB and a profile of 70 entities is 5.3 KB. Host tests cut a
  save at five points, flip bits, truncate, and wrap the counter; on the device a save takes 33 to 58 ms, a load 27 to 37 ms,
  and the newest copy survived being damaged and truncated in place. Not tried: a real power cut during a save, and
  the Wi-Fi password and token, which are still only in `.env` (secrets.h): NVS storage for them is not written.

- **Home screen, clock screen and ribbon: how they look and feel.** Photos you sent confirmed the room cards, the modal
  tiles and groups, the media sheet layout, and the ribbon in its healthy state (house check, Wi-Fi fan, battery 100%).
  The corrected battery-percent label (it wrapped onto two lines before) was flashed but not photographed afterwards.
  Not seen on the screen: the ribbon's fault looks (amber refresh for reconnecting, coral lock for a rejected token, the
  slash for no Wi-Fi, coral battery at 15% or less), the charging bolt, the details card, the offline veil, and the clock
  screen (the AM/PM and weather-row placement are my guesses). The thresholds are mine and unconfirmed: Wi-Fi arcs at
  -60 and -72 dBm, low battery at 15%.
- **Media sheet on a TV or projector.** Checked on a speaker that was playing (volume reported as 0, which is what HA
  sent) and in self-test. The first media entity the self-test opens is off, so the source row, the 15 s power hold and
  the button commands were never run against a TV or a projector in the self-test. **By the owner:** on 2026-12-21 the TV and projector buttons opened no sheet (fixed); on 2026-12-23 he used the sheet on the
  TV-attached player and found the volume showing 0 until he moved it, because Home Assistant reports no volume for that player (he left it as it is). He did not report on the source row, the power hold or the other buttons.
- **Taps.** Finger taps on room cards, tiles and the `⋯` button on tiles that have a sheet were not logged; the self-test calls the
  handlers. The owner has used them by finger since 2026-12-21 (room modals and their groups, the lamp sheet: "I tapped them all", with the commands in the log; the thermostat sheet, 2026-12-24) and reported what he saw rather than each tap, so the results below are his reports, not captures. Scenes and toggles (lights, plugs, fans, humidifiers) run `scene.turn_on` and the toggle services from a tap
  handler that is host-tested for mapping (`test_tile`) but was not run against HA by a finger.
- **Heap margin and memory layout.** `env:live` and its descendants now use `-DSTRIP_ROWS=36 -DLVGL_PSRAM`: two 90 KB draw strips in internal RAM and all of LVGL's allocations in PSRAM (`gallery/lv_alloc.cpp`; ESP-IDF's own malloc only uses PSRAM above 4 KB). Measured with `env:live_perf` (`PERF_FLAGS="..." pio run -e live_perf -t upload`, each `[perf]` line is ten forced full-screen redraws), same board and profile, biggest room (16 entities) open:

  | Layout | Internal free at room open | Lowest | Full redraw: home / room / lamp sheet / thermostat sheet / clock (ms) |
  |---|---|---|---|
  | strips internal 36, LVGL in internal (the old default) | 96 KB | 64 KB, largest block 30 KB | 144 / 166 / 164 / 181 / 173 |
  | internal 24, LVGL internal | 156 KB | 122 KB | 163 / 187 / 183 / 209 / 201 |
  | internal 24, LVGL in PSRAM | 214 KB | 176 KB | 166 / 191 / 185 / 213 / 209 |
  | **internal 36, LVGL in PSRAM (now the default)** | **151 KB** | **118 KB, largest block 75 KB** | **145 / 166 / 164 / 183 / 174** |
  | strips in PSRAM 24, LVGL in PSRAM | 332 KB | 295 KB | 202 / 227 / 221 / 250 / 245 |
  | strips in PSRAM 36, LVGL in PSRAM | 331 KB | 293 KB | 183 / 206 / 206 / 227 / 225 |
  | strips in PSRAM 72, LVGL in PSRAM | 331 KB | 293 KB | 170 / 195 / 193 / 217 / 224 |

  Later, `-DJSON_PSRAM -DNEW_PSRAM -DTASK_PSRAM` moved the state store's JSON, the app's C++ allocations and the Home Assistant task's stack to PSRAM too: at self-test start 250 KB free with a low of 225 KB (it was 151 and 117), frame time within about 1 %; the flush task's stack stays internal because in PSRAM it cost 2 to 3 % (06-performance.md section 5.1).
  All of the optimizations, with the reason for each and what was dropped, are in [06-performance.md](06-performance.md). The LVGL allocator costs 1 to 3 % in frame time and frees about 60 KB; strips in PSRAM cost 2 to 21 % depending on their size and free another 120 KB we do not need. A full redraw is flush-bound (about 90 to 97 ms, the CPU push through M5GFX at about 28 MB/s) plus 55 to 130 ms of rendering, and 36-row strips flush about 8 ms faster than 24-row ones (fewer calls). Animations (a room or sheet opening) redraw only what changes: 1 to 5 ms per frame, 110 to 215 frames over the transition, with one full-screen frame (the max, 160 to 250 ms) at the start. The default's full self-test (six sheet kinds, the clock, settings, a lamp edit that HA does not show and one it does, a 10 s Wi-Fi drop) had a heap low of 113 KB and was live again 1.9 s after Wi-Fi returned. Not looked at: whether the screen draws correctly with the strips in PSRAM (nothing was compared on the panel), which is one reason not to use them. Frame rate in use (as opposed to forced full redraws) was not measured, and the media edit was skipped in the last run because every player was off.
- **Draw speed.** The flush was the larger half of a full redraw: M5GFX's `pushImage` writes the landscape strip into the portrait frame buffer one pixel at a time (about 90 ms per frame), and it ran on the same core and in the same call as the rendering, so the two added up. Three changes, measured with `env:live_perf` (forced full redraws, ms, home / room / lamp sheet / thermostat sheet / clock):

  | | home | room | lamp sheet | thermostat | clock |
  |---|---|---|---|---|---|
  | before (M5GFX `pushImage`, same core) | 145 | 166 | 164 | 183 | 174 |
  | flush on the other core (`FLUSH_TASK`) | 100 | 114 | 115 | 119 | 117 |
  | direct copy into the frame buffer (`FAST_FLUSH`) | 111 | 131 | 129 | 149 | 139 |
  | both | 87 | 103 | 104 | 87 | 113 |
  | **both, with the PPA doing the rotation (the default)** | **34** | **49** | **52** | **34** | **55** |

  `FAST_FLUSH` (`gallery/fast_flush.cpp`) rotates the strip into the frame buffer (landscape pixel x, y is at row x, column 719 - y) with 32-bit stores and writes the cache back once per refresh instead of per strip. A first version that wrote back per row was slower than M5GFX (copy 53 ms plus 82 ms of write-back per frame). At start it draws three random strips with M5GFX and with itself and compares all 3 x 1280 frame buffer rows; 0 differed, and it falls back to `pushImage` if any differ or the frame buffer is not found. `-O2` and `-O3` for LVGL made no difference to render time (`-O2` run: 55.9 against 55.7 ms for the home screen). The CPU copy of 1.8 MB into PSRAM in 72-byte runs cost about 54 ms (67 ms with the renderer running, they share the PSRAM). `FAST_PPA` hands that to the ESP32-P4's pixel processing accelerator (`esp_driver_ppa`, scale-rotate-mirror, 270 degrees counter-clockwise = a clockwise quarter turn): the strip is the input picture and the output block is a window of the frame buffer, so the flush is 19 ms per frame and the CPU is idle during it. Rendering also got faster (home screen 55 ms to about 31 ms with nothing overlapping): shown by a test that has the CPU read the frame buffer footprint after each strip (render back to 55 ms), so it is the CPU's cache traffic displacing LVGL's data, not write-back; see 06-performance.md 4.3. The same start-up comparison against M5GFX runs for the PPA path (0 of 3840 rows differ, read back from memory) and it falls back to the CPU copy if it differs or the PPA is not available. A full self-test on the default build (lamp and media edits, Wi-Fi drop) had a heap low of 110 KB and was live again 1.8 s after Wi-Fi returned. LVGL's two software draw units (`LV_USE_OS` FreeRTOS, `LV_DRAW_SW_DRAW_UNIT_CNT 2`) were tried on top and made it slower (home / room / lamp sheet / thermostat / clock 55 / 80 / 74 / 55 / 89 ms against 34 / 49 / 52 / 34 / 54) and cost 14 KB of internal RAM, so they are not used; the cause was not looked into. Not tried: LVGL's own PPA draw unit (`LV_USE_PPA`) for fills and images, and reducing what the heavy screens draw (shadows, gradients). Rendering is about 30 ms of a full redraw now; the flush (19 ms) runs alongside it. Whether the panel shows the same picture was checked only by the frame buffer comparison above, not by eye; the cache is written back at the end of a refresh, so a strip shows at the end of the refresh rather than as it is written.
- **New sheets: humidifier, purifier, vacuum.** On the device only the self-test has run them: they build and free cleanly
  (heap returns to the same value, three rounds, 106 to 114 KB with one open). They have not been tapped: the layout, the
  commands (`set_humidity`, `set_percentage`, `set_mode`, `set_preset_mode`, `start`, `pause`, `return_to_base`, `locate`,
  `set_fan_speed`) and the 6 s hold have not been seen against the real devices, and neither has a vacuum with a feature
  the layout does not expect. The vacuum's Rooms and Settings tabs from the mock are not in the live sheet.
- **One bookkeeping for the live sheets.** The veil, the hold after an edit, the verdict and the note line are `LiveCore` in
  `gallery/sheets.cpp`, used by the lamp, media and control sheets (the thermostat keeps its own: it also has the commit timer).
  The move changed one thing you can see: the lamp and media veils were at opacity 140 and are now 60 like the control sheets
  (the text under them stays readable; 4.7:1 for dim text). On the device the self-test ran, for the lamp and for a playing
  media player, an edit that HA does not show (note after 6.0 and 6.2 s, sheet reverts) and one that it shows (echo, hold
  ends), nothing sent; the Wi-Fi drop with a lamp sheet open was live again 1.8 s after. The media sheet's power hold (15 s)
  and its offline veil were not run after the move.
- **Clock and weather data.** The time comes from the board's RTC at boot (it held a valid time at both boots tried; a board
  whose RTC battery is flat starts as before and says "Waiting for the time" for about 6 s). The RTC is written after the
  first SNTP sync and never again, so a long run without a reboot is not re-synced. Weather updates while the clock is up
  were not watched through a real change; the high and low arrived once from the real instance (60 and 47) and were not looked
  at on the screen. The profile keeps one weather entity (the first `weather.*` found).
- **Settings sheet.** The Display tab and the Setup tab were looked at on the panel (screenshots taken from a build, 2026-12-22), Set up again
  (Cancel and Restart) was run by a finger, and the page's PIN screen was tested against the panel. Not done: the Display
  tab's dim and brightness controls by a finger since the Setup tab was added. The brightness slider moves the backlight as it is dragged
  and the profile is saved when the sheet closes, so a power cut with the sheet open loses the change. The dim choices are 30 s, 1 min, 2 min,
  5 min and 10 min; a profile with another value shows none selected. There is no screen-off timeout.
- **Accessibility of the home screen (2026-12-21, WCAG 2.1 AA, by reading the code and computing contrast from the tokens).**
  Fixed after the review, none of it seen on the screen yet: the offline veil is 24% (it was 55%), so dimmed state text is
  4.7:1 and names 9:1 (were 2.4 and 3.9); the veil only dims, so rooms still open and lists still scroll offline, and a tap
  that would send a command says "Not sent: no connection" (sheets still open and show the last known state); the room
  modal's sub line says "last known" while offline; tile state, room summary, section headers and the fault word are 32 px
  (were 26; tile names and the battery percent stay at 26); a page arrow in the room modal's header (and under the room
  grid when there are more than 9 rooms) is the tap alternative to dragging; `⋯` has a 100 px hit area and tile names stop
  before it; the empty Wi-Fi arcs are 4.0:1; the notice sits left of the fault word, so they cannot overlap; the idle floor
  is 30 s (was 10); the connecting spinner becomes a static refresh symbol after 30 s. Not changed: the `⋯` button stays
  72 px visible (6.2 mm), tile names still end in "…" when long, the ribbon has no "tappable" cue, and 4.1.2 cannot be
  met (no screen reader). The 32 px layout (tile state, room summary) has not been looked at: a long state such as
  "Heating · 72°" must fit 356 px. The page arrow's placement beside the close button, and its direction at the end, are
  unseen. The review did not cover the clock screen, the media sheet or the status card's own layout.
- **Tile motion.** Seen on the panel only in a debug build that forces every tile of a room into motion (screenshots of the moving and the still version,
  cost in [06-performance.md](06-performance.md) 6.2) and the Settings control. A real playing speaker was seen too (2026-12-23, `-DMOTION_LIVE`:
  the room opened, its tile's bars at different heights in two screens 300 ms apart, the other tiles still, the drawing core 4.6% busy over 5 s, nothing
  sent to the speaker). Full motion (the default) was seen working by the owner on 2026-12-23. The Reduced setting was then tried by finger and worked (the bars stood still after it was chosen and after a power cycle, by the owner's report; the serial log shows the save, `settings saved … motion=reduced`, and did not catch the restart, because the USB capture did not survive the power cut). The owner set Motion back to Full and saw the animated symbol, and tried the air purifier (a fan kind) too. Not seen: a fan changing speed, a vacuum cleaning; the pause under the clock screen watched by eye (the timings show it); how
  the bars and the turning icon look at 1 to 2 m. The fan's period comes from `percentage` (a fan that reports only preset modes turns at 1.8 s a turn).
  Nothing stops the motion after a time: it follows the device, and Reduced is how a person turns it off.
- **Alert banner** (2026-12-23). A door or window sensor that goes from closed to open raises a card at the top of the screen: the door icon, "<name> opened",
  "Tap to close", in coral, for 7 s, over everything including the clock screen (the banner covers the top of the clock digits while it shows). Up to
  three wait their turn; the same words are not queued twice. It never fires from "unavailable" to open, so a Home Assistant restart or the first
  snapshot cannot flag every open door. On a dimmed panel it brings the backlight up; the idle timer waits until the banner is gone. The serial log says
  "alert shown" and never the words (they carry a device's name). In Reduced motion it just appears; otherwise it settles 16 px.
  Seen on the panel with `-DALERT_DEMO` (a made-up "Demo door opened", not a real door): on the home screen, and over a dimmed clock screen (the backlight came up,
  the banner went after 7 s, the dimmed state was kept as before). By finger (`-DALERT_FINGER`, three made-up banners queued: two doors, then a lost link): the owner reported "it worked" (2026-12-23) without itemising it, so what is
  known is that the taps and the queue behaved as the owner expected. Not stated by the owner, so not recorded as seen: the amber banner closing by itself after 7 s, the banner over a
  dimmed clock screen by finger, a real door opening, a real outage, or the banner at 1 to 2 m.
  **Found on the way:** an object sliding in from above the top edge of the screen (start y at -96) hung the panel (no more serial output, touch dead),
  in two of the first four runs; the same animation starting at y = 0, and no animation, ran without a fault. The cause was not traced (the display
  port's flush is the suspect; traced later, see the display freeze entry below). Nothing else on the panel starts above the screen. Two other faults were fixed in the same code before that: deleting a
  one-shot timer inside its own callback (LVGL deletes it again afterwards), and deleting the banner inside its own tap event.
- **Press scale** (2026-12-23). While a finger is on a tile, a room card or a button made with `ui_button`, it shrinks to 97% (scale 248 of 256) about its centre over 120 ms (ease-out) and
  eases back on release, on top of the existing lighter pressed colour. It is an LVGL style transition on the pressed state (`ui_press_scale`), so nothing runs unless a control is pressed. In
  Reduced motion the scale is off (the colour change stays); the setting takes effect at once for tiles and cards and for any button made afterwards. Not applied to switches, sliders, the
  choice groups or the keyboard keys: they are not `ui_button`s. Seen on the panel with `-DPRESS_DEMO` (the pressed state set from code, not a finger): a card and a tile at the full 97%, the card 70 ms
  into the change; the drawing core 136 ms busy over 0.6 s for a card and 298 ms for a tile (most of it the 120 ms of scaling; a scaled object is drawn through a layer), internal heap 237 KB
  before, during and after (no layer memory taken from it). Not seen: by finger, a button's scale, the Reduced setting on it, or the cost under a finger that stays down on a busy room (not measured).
- **Display freeze, found and fixed** (2026-12-23). The panel froze twice (screen and touch dead, serial silent), the second time while the owner opened and closed room sheets again and
  again. A reset right after the freeze printed the saved program counters: core 0 idle, core 1 in LVGL's `wait_for_flushing` (`lv_refr.c:1500`), so a flush never completed. The flush task was
  blocked inside the strip push (the only blocking call there is the PPA's). The IDF driver's blocking mode waits on its semaphore with `portMAX_DELAY` (`ppa_core.c:468`), so one transaction that never completes freezes
  the display for good. The engine does hang: after a 200 ms limit the panel waited 2 s more and nothing came ("the engine is stuck"), so it is not a late interrupt.
  **Which strip.** Every stall seen was a thin odd strip at the bottom edge of the screen: 1280 x 5 at y 715 to 719 (a stress run that pressed room cards from code), 1280 x 7 at y 713 to 719 (twice: by finger,
  and a room open/close loop with no finger, at strip 892, within the first minute). A strip's rows become frame buffer columns, so that strip is a 10 or 14 byte wide block at the left edge. Not the size alone: odd heights
  elsewhere ran thousands of times, and a start-up probe of 216 strip sizes (1 to 12 rows, three widths, six rows, 20 repeats each) on an idle system passed. The cause inside the PPA was not found; what is known is where it happens.
  **Fix, two parts.** (1) `ppa_blit` (gallery/fast_flush.cpp) is non-blocking with a completion callback and waits up to 200 ms; if the engine does not answer, it waits up to 2 s more only to log whether it was late, then that strip is
  copied by the CPU, the PPA is switched off until the next boot and "[port] PPA did not finish a strip in time; copying by CPU from now on" is logged. This turns a frozen panel into a slower one. (2) gallery/lv_port.cpp rounds every
  redrawn area to whole 8-row bands (`LV_EVENT_INVALIDATE_AREA`: y1 down to a multiple of 8, y2 up to one less than a multiple of 8; the screen is 720 rows, so nothing is clipped), so no thin odd strip reaches the PPA
  and every block is 16 bytes wide on a 16 byte boundary.
  **Checked** (debug builds on the panel, real Home Assistant, nothing sent to devices): a room sheet opened, left to settle, closed and left to settle, rooms 0 to 3 in turn (`-DROOM_STRESS`, 900 s). Without the rounding: stalled at strip
  892 within the first minute (the fallback then took over: 422 busy windows, 53,700 redraws, 5.4 ms average, 3.0 ms flush per redraw, worst 2,228 ms for the timeout). With the rounding: 420 rooms opened, about 65,000 redraws, no stall,
  no timeout, the PPA in use throughout, 3.9 ms average and 1.0 ms flush per redraw (the unrounded PPA, from the two busy windows seen before its stall: 3.9 and 1.3), worst 83.5 ms, internal heap low 239 KB (the same as before).
  The fallback itself with `-DPPA_FAULT` (strip 500 never handed to the engine): timed out, logged, the panel went on running. Also seen by finger on the unrounded fix: one real stall, survived with the fallback and no visible freeze.
  **Accepted by the owner** (2026-12-23) after about 10 minutes of ordinary use on the normal `env:panel` build (serial capture: 60 rooms opened, 24 taps, no stall, no "PPA did not finish" line, no reset); it is not a soak.
  If a freeze or a slowdown comes back, the first thing to read is the serial log for that line.
  **Not checked:** a stall of a strip shape other than the bottom thin ones (the run is evidence, not proof: it covers one usage pattern for 15 minutes), the normal `env:panel` build by finger after the rounding, and a run of hours.
  The first note above that called it "rare and random" was wrong: one real stall happened within a minute of normal use. Debug flags: `-DFLUSH_WATCH` (logs a strip the flush task is stuck in), `-DPPA_FAULT`, `-DPRESS_STRESS`, `-DROOM_STRESS`,
  `-DFINGER_PERF` (a line every 2 s that the screen redrew: refreshes, average and worst refresh time, flush time, time share, touches, heap).
- **Room open: tiles built a row per tick, after the slide** (2026-12-23). Opening a room made every tile (7 objects each) inside the tap, then started the slide: 36 ms on average and up to 50 ms inside
  `home_open_room`, and in the same handler pass as the first frame's render (84 ms) up to 131 ms. The owner saw it as a stutter at the start of the slide. Now `home_open_room` plans the list (section headers and tiles),
  starts the slide with an empty grid, and a timer makes a row of three tiles per 33 ms tick starting 240 ms later (after the 220 ms slide; each tick 3 to 6 ms). The pager arrow and the layout are settled on the last tick, a state
  that arrives for a tile not made yet is kept in `g_states` and used when the tile is made, and closing the sheet stops the build. **Measured** on the panel (real Home Assistant, nothing sent; rooms opened and closed from inside the
  LVGL handler, as a tap does, 69 each, `-DROOM_STRESS -DSLOW_LOG`): time in the tap 36 ms (max 50) before, 13 ms with a first row made before the slide; handler passes over 100 ms 47 (worst 131 ms) before, 0 with the first row, 1 with
  none; refreshes over 40 ms per open and close 7.2 before, 6.8 with the first row, 5.3 with the tiles after the slide (open 3.6 to 1.8, close 3.2 unchanged). Owner by finger: the first version (first row before the slide) was better but
  not smooth enough; the tiles-after-the-slide version is not yet judged by eye.
  **What the slide costs** (what was tried, all with the same loop): the slide's frames stay at 41 to 85 ms (mean 55) because every frame repaints the sheet. Hiding the home screen under the sheet (a test, not kept: it leaves a black backdrop):
  open 3.6 to 1.2 and close 3.2 to 1.7 slow frames, so the content under and on the sheet is the cost. Moving the sheet by its position instead of a style translate did not help (6.9 against 6.8; LVGL already picks the sheet as the covering object
  for a strip inside it once it is open, checked with `lv_refr_get_top_obj`). A first run of that test was wrong (the animation was not switched over, the sheet never came on screen, and it showed 1.8): the lesson is to look at a screen before
  trusting a frame count. A first version of the loop opened rooms outside the handler and missed the stutter entirely; the loop now goes through `lv_async_call`. **Not done:** a cheaper slide itself (a snapshot of the sheet moved as
  one image, a fade, fewer or shorter steps); the close slide's 3.2 slow frames. Not checked: the tiles appearing a row at a time, by eye.
- **Sheet slide shortened to 200 px** (2026-12-23). A sheet no longer travels its whole height (520 or 640 px) on open and close: it appears 200 px below its place and settles up, and closes by settling down 200 px
  (`kSheetSlide` in gallery/ui.cpp; the scrim still goes on and off at once). A frame takes 40 to 85 ms, so the slide is 3 to 4 frames and the first jump was about 280 px; now about 110 px. Same loop as above, 69 opens and closes:
  refreshes over 40 ms per open and close 5.0 against 5.3 (the frames cost the same), but handler passes over 100 ms are back at 0.55 per open (worst 126 ms): the first frame now shows the sheet and the dim layer together. Judged by the owner by finger: "good enough" (opening and closing), not itemised further.
  Other values to try if it is not right: 320 px, or a longer slide. Still not done: the close slide's frames cost the same as before (about 3 slow frames).
- **Alert wording and banner behaviour after the UX-copy review** (2026-12-23). All five findings made: a door's name is cut to 24 characters (UTF-8 safe) before " opened" is added; "Lost connection to Home Assistant" is now
  "Home Assistant connection lost" (the same pattern as "Wi-Fi connection lost"); the refused-sign-in banner stays 60 s (`kAlertHoldMs`) and gives way to a banner that arrives (cut to 7 s from then), with the hint "Tap to set up" and a tap that
  closes the room or sheet, wakes the clock screen and opens Settings on the Setup tab; and a mint "Back online" notice (check icon, 7 s) follows an outage or refused-sign-in alert once, never after a blip that raised none. Not for ever on purpose:
  a banner holds the dimmer off, so one that stayed overnight would burn the display in. `banner_show` takes a tone (coral, amber, mint), a time, a hint and a tap action. 293 host tests (the alert tests now cover the name cut, the notice and the hold). Seen on the panel
  in screenshots from `-DALERT_FINGER -DALERT_SHOTS` (a door with a long name keeps the verb, "Back online" in mint, the refused sign-in in amber with "Tap to set up") and by the owner on the panel ("looks great"; the owner's words, not itemised).
  By finger on the demo build (`-DALERT_FINGER`, made-up banners, nothing sent): the owner tapped all four and "all of them work", including the refused-sign-in banner opening Settings on the Setup tab (not itemised further; Set up again was not pressed).
  Not checked: the notice after a real outage, a real door at 1 to 2 m, other languages.
- **Quick switch on the room card** (2026-12-23). The left 100 px of a room card (a 72 px round button with the room icon, a thin line after it)
  switches the room's lamps and plugs: all off if any is on, else all on (`hacore::room_power`, five host tests, 298 in the whole suite); the rest of
  the card opens the room. `HomeHooks::power(entity, on)` sends one call per device (`tile_tap`), false when the 16-call queue is full; the owner
  hook is `on_power`. `-DPOWER_DEMO` changes only the display and sends nothing; `-DPOWER_SHOTS` toggles room 0 twice and dumps three screens.
  Card text is now "N of M on" (no change to any font size). Seen on the panel on the demo build, by screenshot and by finger (the owner: "this is
  what I am looking for"); the normal build was then flashed, so its first real switching is the owner's. Not checked: the pressed look of the strip
  (coded, not captured), a room with more than 16 lamps and plugs, the note texts on a real outage.
- **About page, branding and the easter egg** (2026-12-23, M7). `include/branding.h` holds the product name (Gundam Tab), version, licence, setup-network
  and host-name prefixes and the six words of the name; the setup page, the access point name and the start-up screen read it. `extra_script.py` writes
  the git revision, date and a "local changes" flag into `include/build_info.h` (in `.gitignore`). Settings has a third tab, About (two cards: Version, Build,
  Panel; Address, Wi-Fi, Home Assistant, Memory, refreshed every 2 s; then the licence and the name spelled out). Seven taps on the Version row, each
  within 2 s of the last and with no hint, play the start-up HUD in `gallery/egg.*` (checks, G U N D A M typed line by line, four bars from live
  readings: heap, PSRAM, link, render time; the picture fades in first when `boot_art.h` is present; a tap closes it; Reduced motion shows it at once).
  The spec's "core load" bar is left out (nothing measures it) and there is no Close button (a tap anywhere closes). Seen on the panel by screenshot (all three
  tabs, the sequence with the head); the owner saw the About tab and asked for the clean-up. **By the owner:** he played it by hand on 2026-12-24 ("the function works", then the UI clean-up that follows) and reported on 2026-12-25 that he had checked it, without detail.
  Not checked: the Reduced-motion path, the sequence at 1 to 2 m.
- **Settings layout pass** (2026-12-23). Measured from the panel's own screen dumps (exact pixels) and fixed: the tabs are symbols (screen, network, information;
  new `info` icon) centred in 108 x 64 buttons; the close button and the tab strip are both 76 px, 6 px from the sheet's top, the strip centred on the screen
  and the close button 32 px from the right edge (`sheet_new(..., tidy_header)`, Settings only); every row fills 1216 px to the pixel (`ui_group` spreads the
  leftover pixels); gaps are 16 px from a label to its control and 32 px from a control to the next label; text inside cards starts 28 px in; the Set up again
  button is 32 px above the bottom edge; buttons have radius 16, cards 20. Rules are in 03 under "Settings sheet layout". Not checked: other sheets (they keep
  the older header), finger taps on the moved buttons.
- **Manage devices on the panel** (2026-12-23, M3f). Settings has a fourth tab, Devices: every device in the layout, by room, with a Shown/Hidden switch, and
  **Save and restart**. A hidden device moves from `Profile::entities` to a new `Profile::off` (kept whole, with `at`, the number of shown devices before it, so
  showing it puts it back in place; the JSON field `off` is omitted when empty, and firmware that does not know it keeps it as an unknown field). `hacore/visibility.*`:
  `device_rows`, `apply_visibility` (refuses to hide the last device, because an empty layout makes the next start rebuild from Home Assistant) and
  `save_visibility` (refuses a stale copy with the generation check; writes only on a change; carries the panel's in-memory settings with it). 13 host tests
  (314 in the suite). `settings_closed` now keeps `g_generation` current, so a list opened after a Settings close is not seen as stale. On the panel, with the real
  layout (67 rows; the tab builds in 323 ms, 348 objects): screenshots of the list, after two switches, scrolled; and a debug run (`-DDEVICES_SHOT`) that hid one real
  device on flash, read it back (66 shown, 1 hidden), showed it again (67, 0) and found the profile identical to before (generation 24 to 26). The restart itself
  after Save and the finger scroll were not tried. Not built: adding a device the layout never had (needs the registries; the setup page does that), moving a
  device to another room, renaming.
- **Factory reset: Erase everything** (2026-12-23, M6). Settings > Setup, far left of the bottom row (Set up again is at the far right). It asks once in the
  same row ("Erase everything? This can't be undone." with "Deletes Wi-Fi, token, devices and layout. Home Assistant is not changed.", buttons Keep
  everything and Erase), then `hacore::erase_all` deletes both slots of the device configuration and of the profile (`Storage::remove`, new; `FsStorage`
  on LittleFS), stops the setup-from-a-computer service and restarts; the empty panel opens its setup mode by itself. If a file could not be deleted the
  row says "Could not erase everything. Try again." and "Some saved details are still on the panel." (a second try finishes the job). Only the files
  of this build's prefix go, so `env:live_home`'s files are not touched. Three host tests (everything gone including a copy from newer firmware, a prefix,
  a file that cannot be deleted; 301 in the suite). On the device: `FsStorage::remove` checked on a scratch file (`-DERASE_SHOT`: write, read, remove, read,
  remove again: PASS) and the three screens (rest, asking, failure) photographed by screenshot from that build, whose hook never erases. **Not run:** the real
  erase on the wall panel, because it deletes its setup; the first real one is the owner's (the panel then needs the phone setup again). Copy went through
  the ux-copy review. Not checked: the confirmation by finger.
- **Picture behind the start-up screen** (2026-12-23). `tools/make_boot_art.py` turns a line-art PNG into `live/boot_art.h` (920 x 655, 117 KB run-length
  coded, one byte per pixel: tint in the top two bits, ink in the low six; the header is in `.gitignore`, the code builds without it). `boot::begin()` draws
  the frame, fades the picture in alone over 1 s (12 steps: 30 ms painting straight into the canvas buffer, about 60 ms pushing it) at 40% strength with
  three tints, then draws the rest and starts the animation's clock. The picture is kept in a PSRAM canvas (the "plate", 1.2 MB, freed by `end()`), so
  every place that cleared a rectangle to the flat colour now calls `bg_fill`, which puts the picture back, and text is drawn with no background box. The
  expansion words type in regular, and when the animation is done `finish_words` sweeps them to white, drawn twice a pixel apart and ringed in 2 px of the
  background colour (`animation_done` waits for it). Seen on the panel by screenshot (finished state, and the "No answer" card over the picture) and by
  eye: the owner said it worked. The PSRAM gauge reads about 1.3 MB higher during boot (3.2 MB). Not checked: the sweep itself (a letter may flicker for a
  frame), the card being dismissed and the words coming back, a failed plate allocation (it logs and draws flat), contrast of the thin lines
  under the small grey text measured only by eye.
- **Setup page wording after the UX-copy review** (2026-12-23). Eight changes in `assets/web/setup.html`: the lockout warning names
  its subject ("Computer setup turns off in 1 minute"); the PIN lockout says "turn it on again ... That gives a new PIN"; step 3 says
  "Home Assistant found these. All are ticked"; the left-out note reads "3 more were left out: hidden in Home Assistant, technical sensors
  or duplicates"; the changed-list error is one step ("Reload this page"); step 4 is "Name your panel and finish" and the name hint says
  where it shows; the dim setting is now "Show the clock after" because the panel shows the clock first, then dims. `setup_page.h` was
  regenerated (`tools/embed_page.py`), 293 host tests pass, the page script passes `node --check`, `env:panel` builds. Flashed to the
  wall panel (`3a5790d`); the owner opened the page and said it worked. The panel's Display tab label changed to match ("Show the clock
  after", was "Dim the screen after"). Not itemised by the owner: the lockout and one-minute warning wording, and whether the top-left
  title is the panel name (assumed, not confirmed). Not checked: other languages, a narrow phone.
- **Light glow and tile cross-fade** (2026-12-23). A tile's fill, border and icon colour now change over 350 ms (smoothstep, driven by the same 33 ms timer as the
  other motion, which starts for the fade and stops when nothing moves; at once in Reduced motion and under the clock screen). A lit light tints its tile with its own
  colour when it is clearly coloured (`hacore::glow_colour`: rgb_color with saturation of at least 30%; a white or warm-white light keeps amber), the tint strengthens with the
  brightness (mix 40 to 100 of 255; 64 when the brightness is unknown), and the border and icon are that colour lightened 27%. The spec's "shadow" glow is **not** a shadow: blurred shadows
  halved the frame rate in the M0 measurements ([06-performance.md](06-performance.md)), so this is a flat tint, as that note advises. The state text still says "On · 80%".
  Three host tests (coloured, white and unlit or malformed). Seen on the panel with `-DGLOW_DEMO` (four lights of one room forced on in red 100%, green 40%, blue 80% and uncoloured 60%; not their real state):
  a screen 150 ms in showed the tiles part-way between off and lit, and one at 1 s the four tints, the dimmer green weaker than the red. White text on the four fills measured 7.7 to 10.7:1 from the
  screenshot. Not seen: by finger or eye on a real coloured light, the fade for a light changed from Home Assistant, the cost of a fade (not measured; it lasts 350 ms on the tiles that changed), or a colour-temperature light (it
  reports a near-white rgb_color in Home Assistant and keeps amber; no real one was checked). **Owner's finger test (2026-12-23):** with the Kitchen lights set to a purple, the tiles in the open room turned purple, but the home screen's room card stayed amber. That was a
  gap in what I built, not a fault: I had left the card out. Fixed the same day: a room card is tinted by its lit lights too, in the colour of the brightest lit light that has a colour of its own (amber when
  none has), with the same 350 ms fade. Seen with `-DGLOW_CARDS` (one light each in the first three rooms forced red, green and blue; Kitchen's real lights were already purple at 100%, so
  that card stayed purple, as the rule says): a screen 150 ms in showed the cards part-way, one at 1 s showed red, purple and blue cards. By finger (2026-12-23): the owner ran the checks I listed for the card (purple Kitchen card, a colour change, off, white back to amber, other rooms, Reduced motion) and reported "it worked", without itemising them; taken as those steps
  behaving as described, with the same caveat as the other finger tests that no step is recorded separately. Several lit lights of different colours
  in one room show only the brightest one's colour; the "N on" count still counts every device.
- **Ambient mode** (2026-12-23). The clock screen already was the ambient screen (time, date, weather, the forecast range; it starts after the dim timer, dimmed,
  and a touch wakes it). Added: a lights line under the weather ("All lights off", "2 of 9 lights on", "All 9 lights on", "Light on"; hidden when there are no
  reachable lights; `hacore::lights_summary`, 4 host tests; the bulb is amber while any light is on, and the words say it anyway), and a **Clock screen** button on
  the status card (tap the ribbon) that shows the clock screen and dims at once, as the dim timer does. The spec's separate "ambient preview" in Settings is
  not built: the button is the same thing in a place that is easier to find. Seen on the panel with `-DAMBIENT_DEMO` (real state, nothing sent): the status card with
  the new button, then the clock screen with "All lights off" (24 reachable lights, none on), backlight dimmed. By finger (2026-12-23): the owner ran the checks I listed (a light on, the Clock screen button, the line following a light switched off, a tap to wake, the dim timer reaching the
  clock screen) and reported "it worked", without itemising them. Taken as: those steps behaved as described; the optional alert over the clock screen was not stated, so it is not recorded as seen.
  Not seen: the line at 1 to 2 m, the line under the clock's burn-in drift by eye (the drift is at most 14 px and the line sits at y 646 to 686 of 720).
  Not built from the spec: the outside temperature is there (weather row); a "doors status" on the home screen is not.
- **Connection-lost alert** (2026-12-23). `hacore::LinkWatch` is fed once a second with Wi-Fi, Home Assistant connected and token refused. After the link has
  been up once, an outage of 10 s raises one amber banner, once per outage: "Wi-Fi connection lost" (Wi-Fi down) or "Lost connection to Home Assistant";
  a refused token raises "Home Assistant refused the sign-in" at once, once. A shorter blip raises nothing, nor does anything before the link was first up (the
  start-up screen owns that), and there is no banner when it comes back (the ribbon shows it). Seven host tests cover those cases, including the millisecond
  counter wrapping. On the panel only the banner was seen: `-DALERT_LINK_DEMO` feeds a made-up outage to a spare `LinkWatch` and shows its alert (amber, triangle,
  "Lost connection to Home Assistant"); the real watch stayed quiet through a normal start-up in the same build (no false alert). Not seen: a real outage (Wi-Fi or
  Home Assistant switched off), which I did not cause on the owner's network; the banner's wording has not been through `design:ux-copy`.
- **Room card mark** (2026-12-23). A card shows three white bars, left of its arrow, while any device in that room is playing media; they are the
  tile's bars (same beats) and stand still in the Reduced setting and under the clock screen. Shape, not colour, carries it, and the card's text is unchanged.
  Seen on the panel in a debug build (`-DMOTION_LIVE -DMOTION_HOME`, which stays on the home screen and reads the real state; nothing is sent): the
  Living Room card, whose speaker really was playing, showed bars 9/8/15 px high in one screen and 33/23/27 px 300 ms later; no other card had them.
  With `-DMOTION_REDUCED` added the bars were 16/32/22 px in both screens, and the drawing core was 0.2% busy (12 ms in 5 s) against 4.3% moving (217 ms).
  The motion timer used to run only while a room was open; it now starts when a tile or card has something to move and deletes itself when nothing does.
  Not seen: the mark by the owner's eye or at 1 to 2 m; a card with two players.
  **Vacuum ring on the card** (same day): a cleaning vacuum in the room shows a 24 to 40 px ring that grows and fades every 1.6 s, in the bars' place (left of
  the bars when both show), standing still at 34 px in Reduced and under the clock. Not seen with a real vacuum (the owner's is docked and I did not start it).
  Seen with `-DCARD_DEMO`, a debug build that forces the first three cards' states (not those devices' real state): ring and bars together (two cards), and bars alone,
  all moving between two screens 300 ms apart. A ring alone was not seen (the Living Room's real speaker was playing, so that card showed both). Cost with five marks moving (three rings, two sets of bars, one set real): 554 ms busy in 3 s (18%);
  with Reduced, 22 ms (0.7%). A ring costs more than bars (it resizes the object each frame).
  **Fan on the card** (same day): a fan that is on shows the 32 px fan icon turning (one turn in the fastest fan's period; 1.8 s if its speed is unknown),
  standing upright in Reduced and under the clock. The marks pack to the right in the order bars, fan, ring, so only the ones that apply show.
  Seen with `-DCARD_DEMO` (forced states): ring, fan and bars together on one card, ring and fan, and fan alone; the fan was at a different angle in two
  screens 300 ms apart. Cost with seven marks moving (two rings, three fans, two sets of bars): 868 ms busy in 3 s (29%); with Reduced 22 ms (0.7%). A turning
  icon is the dearest mark; a real home will rarely have that many at once. A real fan was not seen on a card (not looked for; the owner's purifier is a fan kind).
- **Profile save during a real power cut** (host tests cut every step; the board was not unplugged mid-save), and a profile
  with extra fields inside `panel`.

### Accessibility review of the setup page, the Settings Setup tab and the start-up screen (2026-12-22, WCAG 2.1 AA)

Checked: contrast ratios computed from the colour values in the code (not measured on a screen); the page in Chrome against a local mock of the panel
(every control has a name, tap sizes, no horizontal scroll at 320 CSS px on all four steps); the rest by reading the code. **Not checked:** a screen
reader (VoiceOver, TalkBack), a phone keyboard or text-size setting, colour-blind simulation, the panel at 1 to 2 m. The panel has no accessibility tree,
so 4.1.2 cannot be met there (same as the thermostat). Findings 2 to 7 (the page) were fixed the same day and re-checked in Chrome against the mock; the
all ten findings are fixed as of 2026-12-23; the panel ones were seen on the screen, none has been touched by a finger.

| # | Where | Finding | WCAG | Severity |
|---|---|---|---|---|
| 1 | Start-up screen | **Fixed** (2026-12-23: 24 px, rows 440 px wide, words and bars moved right, the card narrowed to 412 px; seen on the panel in all four screens). Check-row labels, their status words (NOT FOUND, NO ANSWER, REFUSED) and "NEXT TRY" are 18 px; the project's floor is 22 px and the screen is read from 1 to 2 m | 1.4.4, project rule | Major |
| 2 | Page, LAN | **Fixed** (a message a minute before the end, the clock stops after a save). The 10-minute limit gave no warning: the time shows in the header pill (not announced) and the page jumps to the PIN card when it ends, losing the unsaved choices. It is a security limit, so the "essential" exception probably applies, but a slow typist or screen-reader user can lose work | 2.2.1 | Major |
| 3 | Page | **Fixed.** Show / Hide changes its label and also sets `aria-pressed`, so it is read as "Hide, pressed"; the two buttons (password, token) do not say what they show | 4.1.2, 2.4.6 | Minor |
| 4 | Page | **Fixed.** Network buttons run their parts together ("Home-WiFiStrong"): no space or comma between the name and the signal | 1.3.1 | Minor |
| 5 | Page | **Fixed.** The chosen network differs only by border colour (1.5:1 against an unchosen one) and a pale fill; `aria-pressed` covers screen readers, but low vision gets a weak cue | 1.4.1, 1.4.11 | Minor |
| 6 | Page | **Fixed.** "Step n of 4" is not announced (focus moves to the heading); `aria-labelledby` on the network list's `div` has no role, so it is ignored; error messages are in live regions but not tied to their field (`aria-invalid`, `aria-describedby`) | 1.3.1, 3.3.1 | Minor |
| 7 | Page | **Fixed.** A disabled Continue or Save is dimmed and leaves the tab order with no reason beside it; the device count (`aria-live`) speaks on every tick of a box | 3.3.2 | Minor |
| 8 | Start-up cards | **Fixed** (2026-12-23, 72 px, seen on the panel; not touched by a finger since). Buttons were 64 px high; the project's floor is 72 px | 2.5.5 (AAA), project rule | Minor |
| 9 | Start-up screen | **Fixed** (2026-12-23: the retry bar has a 3.8:1 outline; a working row pulses for 5 s, then stays lit; the outline was seen on the panel, the 5 s stop was not watched). The retry bar says when the next try is only by its length; its track is 1.33:1 on the background. The working status pulses between two colours twice a second for as long as a stage runs (5.3:1 and 13:1, well under three flashes a second, and the words say the same) | 1.4.11, 2.2.2 | Minor |
| 10 | Settings, Setup tab | **Fixed** (2026-12-23: every switch row has "On" or "Off" beside the knob; the On state was seen on the panel, Off and the sheet rows were only built). The switch's white knob on its ON track is 1.90:1 and there is no "On" or "Off" word; the track colour and the knob position still tell the states apart. The same switch row is used elsewhere | 1.4.11 | Minor |

Passes: page text 7.3 to 14.7:1 (hint text 8.8, messages 7.3 to 7.9, white on the blue button 5.9), field borders 3.9:1, focus ring 5.2:1; every field has a
label; focus goes to the step's heading; Enter signs in; no keyboard trap; messages say what happened in words (a bold title), not by colour; controls are 48 px
tall; the page reflows at 320 CSS px and does not block zoom; `lang` is set; the PIN field opens a numeric keyboard. Settings Setup tab: text 7.1 to 14.4:1, PIN
at 56 px, address at 40 px, buttons 80 px, and the restart confirmation names both actions (Cancel, Restart). Start-up screen: text 5.3 to 16:1 on its backgrounds,
every state has a word as well as a colour, the card's meaning is in its title (the border colour only repeats it), the secondary button's border is 3.8:1.
How the page fixes work: Show / Hide keeps no pressed state and its name says what it will do ("Hide password"); a network button's name is the network, a comma and the signal, and the chosen one has a tick; the step is the heading's description; fields point at their message and are marked invalid when it is an error; a disabled Continue has its reason beside it; the device count is no longer a live region. In LAN mode the steps read "Step 1 of 2" (the Wi-Fi and Home Assistant steps are not there). Finding 1 also showed four faults that the larger text exposed or that were already there: the second card button ran past the card's edge, a note wider than the card, a word behind the card cut in half by its edge, and the secondary button's border and text drawn in the wrong colours (a plain `int` colour literal is read as RGB565; the contrast figures in this table were computed for the intended colours). Nothing in this review is open. Not done: a screen reader, a phone, and the panel at 1 to 2 m.

### Accessibility review of the live thermostat (2026-12-21, WCAG 2.1 AA, by reading the code)

Done: while the session is not live a veil dims the controls and readings, the readout says "Last known N°", and a tap
says "Not sent: no connection"; an edit HA does not show within 60 s is undone (this review was written with a 6 s hold; it is 10 s for lamps, media and the control sheets and 60 s for the thermostat since 2026-12-24) with "Thermostat didn't apply that change. Try again";
unavailable mode and fan chips draw at 40% and say "Not available on this thermostat" when tapped; the status line, the
action text, the card labels and the chip text are 26 px (were 22); the status label is 260 px wide (the longest string is
200 px, measured on the device); the fan chips are 88 px tall; heat and cool knobs differ in shape; the close button is
gone on the live sheet; a waiting placeholder replaces "--". The copy went through the ux-copy checklist.
Not done: the Heat/Cool chips inside the dial stay 72 px (6.2 mm at about 294 ppi) because larger ones leave the ring; the
+/- buttons are 80 px. 72 px is the project's floor, not a comfortable size. 4.1.2 (name, role, value) cannot be met: LVGL
has no accessibility tree and the Tab5 has no screen reader. Contrast was computed from the colour tokens, not measured
on the panel, and none of the above has been looked at by me: the veil's 55% dimming and the 26 px text need your eyes.

- **Reconnect, mostly.** A cut socket, 8 s without Wi-Fi and a real `homeassistant.restart` all recover on the device
  without a reflash. The restart was observed only at its end: the probe was live again with 65 of 67 entities about 20 s
  after the request, 67 a few seconds later as HA finished loading, and the slowest UI read in that window was 14.7 ms. The
  transition timeline (backoff steps, auth, subscribe) was not captured; the probe now logs it. Not tried: a token revoked
  while live, an access point that is up but has no route, and a multi-hour soak (a 340 s idle run showed no drift:
  reads steady at 797 per second, internal heap flat).
- **Diff events.** The device applied 13 live entity changes in a 60 s probe run without an error. Attribute removal (`"-"`),
  entity removal (`"r"`) and the Sensi feature switch are covered by host tests on made-up events, not seen live.
- **Real touch on the thermostat dial.** When this was written (2026-12-21, `touches=0` in every capture) the angle-to-temperature
  handler had only been driven by script, and the live commit path (send on release, 0.7 s after the last +/- tap, the hold that keeps HA's old value from overwriting an edit; 6 s then, 60 s now) had been run by a finger only through the mode chips (the owner confirmed the AC responded).
  **Since then, by the owner on the real panel (2026-12-24):** he set temperatures in Cool and Heat (five `set_temperature` calls of 68 and 69 in Cool were refused by Home Assistant and showed in the log), watched the heater start while the panel said it had failed, and on the new dial and mode flow reported setting Cool and Heat as "all good", with the greying barely noticeable. He did not say whether he used the dial or +/-, and Auto was not reported by finger. How long
  a real thermostat takes to show a change was measured on 2026-12-24: the mode echo comes in about 0.4 s, but the thermostat itself takes it up to 30 s later (up to 33 s seen), which is why the thermostat's hold is 60 s.
- **Internal heap with the UI up.** With 2 x 180 KB draw strips the live app had 82 KB of internal heap free at boot and
  the Home Assistant TCP connects timed out (3 s, repeatedly), in two runs of three; with `-DSTRIP_ROWS=36` it had 193 KB (now `-DSTRIP_ROWS=36 -DLVGL_PSRAM`: 211 KB)
  with the client running and connected every time. The cause was inferred from that change, not traced. The frame rate at
  36 or 24 rows is not measured.
- **PSRAM.** The Tab5 has 32 MB (the heap line reports 32768 KB). At boot 30963 KB are free, with the home screen up 30947 KB, with a sheet open about 30500 KB, and the lowest over a full self-test run was 30059 KB: the app uses about 2.2 MB of it, of which about 1.8 MB is there before the UI starts (the size of one 1280 x 720 RGB565 frame, which I take to be the display's frame buffer; not traced). ESP-IDF here sends allocations of 4 KB or less to internal RAM first (`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096`), so every LVGL object and style used to land in internal RAM (now `-DLVGL_PSRAM` puts them in PSRAM, about 0.3 MB), and the two draw strips are in internal RAM on purpose (`DRAW_BUF_PSRAM` is not set; see the layout table under Heap margin).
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

## Thermostat on a real Sensi: what the entity does (measured 2026-12-24)

Four serial captures of the thermostat sheet against a Sensi through Home Assistant, which shaped three behaviours.

- **HVAC protection looks like an idle thermostat.** The entity reports `hvac_action` (`idle`, `heating`, `cooling`) and no lockout attribute. After a
  setpoint that calls for cool (room 71, cool to 70) the action stayed `idle` for 28 s; after Cool to Heat it kept reporting `cooling` for 30 s. The
  mode and setpoint echo came back in 0.4 to 2.5 s throughout, so the 6 s hold is not the problem. `hacore::unmet_demand` names the case (the setpoints ask for
  heat or cool and the reported action is not it) and the sheet writes **Waiting to start** in the status line after 4 s of it, for up to 5 minutes. It is an
  inference: a thermostat's own differential looks the same, and an entity without `hvac_action` gets no label.
- **The entity's limits depend on the mode.** `min_temp`/`max_temp` were 45 to 80 in Heat and **70 to 99 in Cool**. The dial ignored them and offered
  68, which Home Assistant refused (`service_validation_error`, in 15 to 30 ms). `ClimateView` now carries the limits, the handle stops at them, and a drag
  past one says "Thermostat's lowest is 70°".
- **A refusal is not a missing echo.** A refused call is answered at once, so the sheet no longer waits out the hold: it reverts as soon as the result
  arrives, worded by the error code. `service_validation_error` is "Thermostat won't take that value. Try another"; `home_assistant_error` is "Thermostat didn't accept
  that. Try again". One of those was `Unable to set temperature to 70.0. Forbidden`, 1.8 s after the call, and the mode then flipped back to Heat in the next
  state: the Sensi cloud, not a bad value. A retry has not been built; this is the case it would be for.
- **Greyed dial, by calculation (2026-12-25, WCAG 2.1 AA).** While a mode change waits the arc is 2.25:1 on the sheet, the end numbers 2.08:1,
  the +/- buttons 2.52:1 and the handle is close to invisible on the arc. All are under 3:1 (graphics) and 4.5:1 (text) on purpose: they are
  inactive controls, which 1.4.3 and 1.4.11 exempt, and the information is carried by text that passes: the mode name in the dial (15.4:1),
  the header "Switching to Cool. Waiting for the thermostat" (15.4:1) and "Now" (7.6:1). Not checked: a screen reader, and the panel at 1 to 2 m.
  The grey is subtle enough that it was barely noticed in use (you said so); if it needs to read more clearly, raise the end numbers first, since
  they are the one piece of information on the dial that is old.
- **Wording (2026-12-25, `design:ux-copy` review).** Contractions throughout the sheet; every failure note ends with what to do ("Try again",
  "Try another"); the longest, "Thermostat didn't apply that change. Try again" (46 characters), measured on one line on the panel. The status
  line and the tap note differ by one word on purpose: "Switching to Cool. Waiting for the thermostat" is what is happening, "… Wait for the
  thermostat" is what to do. Off says "Thermostat is off. Choose a mode" in the dim grey (a status, not an error), because the empty dial gave no reason.

## Thermostat dial: range, mode first, motion (2026-12-24)

Replaces the 6 s hold and the per-mode limits above where they differ. Rules in `lib/hacore/src/thermo_range.{h,cpp}` (host-tested, `test_climate`), the sheet in `gallery/sheets.cpp`.

Mockup of this sheet, 16 states and an interactive pretend thermostat (private artifact, brought in line with the firmware 2026-12-25): <https://claude.ai/artifact/G2QJhJiuRuo4EAf6JULxHH>; files in [../../mockups/thermostat/](../../mockups/thermostat/).

- **Range.** The panel allows 65 to 85 in every mode (`kPanelMin`/`kPanelMax`; 99 °F is a safety concern and the Sensi's own Cool maximum). The thermostat's limits win inside
  that: Heat 65 to its `max_temp` (80 here), Cool its `min_temp` (65 here) to 85. The Sensi reports Heat's maximum only in Heat and Cool's minimum only in Cool, so the
  sheet keeps the last ones it saw in RAM (`LearnedLimits`) for Auto and for before the first report. The dial's scale is that range; a setpoint already outside it (set
  elsewhere) is shown and the scale widens to hold it. A drag past an end says whose limit it is: "Lowest allowed here is 65°" (the panel's) or "Thermostat's lowest is N°".
- **Mode first.** Heat and Cool are separate setpoints on a Sensi, and `set_temperature` writes the mode the integration currently knows. So a mode change goes out alone,
  the dial locks and shows the mode's name instead of a number ("Switching to Heat"), and the setpoint can only be edited once the thermostat has reported the mode and its
  limits. No number is shown that the thermostat has not reported (the dial reads "--°" until the first state).
- **Hold 60 s for the thermostat** (6 s, then 10 s; the lamp, media and control sheets keep 10 s). A Sensi's early echo is not the thermostat's. On 2026-12-24, Cool to Heat then 76: Heat echoed in 0.4 s,
  the setpoint was sent 5 s later, 2 s after that the state flipped back to Cool 71 (idle), the 10 s hold ran out and the sheet said "Thermostat did not apply that change", and 33 s after the setpoint
  the furnace started and the state read Heat 76, heating. The integration answers "accepted" once the cloud has the command and the cloud reports the old state until the thermostat has taken it.
  While the hold runs a state that does not match the edit is ignored (the sheet says "Setting. Waiting for the thermostat"); a refusal still reverts at once. After 60 s without a match the sheet goes back to what the thermostat reports with the note.
- **Stale action.** An action that cannot be true of the mode (cooling while in Heat) reads Idle (`hacore::shown_action`).
- **Motion** (off with Reduced motion except the ring, which stays on, still): handle glide 220 ms, colour fade 200 ms, a 1.3 s ring on the handle while the command is unanswered, a 240 ms pop on the answer,
  the number at 62% while pending. The words carry the meaning, not the motion: "Setting. Not sent yet", "Setting. Waiting for the thermostat", "Switching to Cool. Waiting for the thermostat".
- **Layout and colour, from measured screen dumps** (`env:thermo_shots`, 13 states over serial, fake data). The selected mode button wears the mode's colour: Heat coral, Cool sky, Auto the light neutral of the other selected controls, Off grey
  (dark text 8.0 to 16.4:1, fills 7.5 to 15.4:1 on the sheet); a coral-to-sky blend for Auto was tried and rejected (muddy middle, banding on the 16-bit panel). Rows sit on a 12 px grid (mode buttons, Fan row, cards); the cards are 428 px
  wide so their edges line up with the mode buttons, and end level with +/-. Segmented controls in a bordered well had their children 2 px off (placed from inside the 2 px border plus the whole 6 px padding): now 4 px on all sides.
  Found the same way: the waiting dot was created and then forgotten; the mode button's pulsing outline was clipped by its group (the border breathes instead); the dial skipped repainting when the handles had not moved, so Off kept Auto's band.
- **Test without touching the HVAC.** `env:thermo_selftest` (`pio run -e thermo_selftest -t upload`) runs `thermo_live_selftest()` once at boot, about 2 minutes: fake states in, recording hooks out, no Wi-Fi.
  It checks no number before a report, a tap not sent at once, one setpoint after 0.7 s, the echo settling it, the 85 cap and its note, the mode going out alone with no setpoint until its echo,
  Heat's 65 to 80 scale, a stale action reading Idle, Auto's learned ranges and 2° gap, the Sensi flip-back (a stale state mid-hold changes nothing and no note appears, then the late match settles it), the 60 s revert, an immediate revert on a refusal, Off locking the dial, the ring with Reduced
  motion, and the sheet closing. `THERMO SELFTEST PASS` on the serial port. It found one fault: the header did not say "Not sent yet" until the 0.7 s commit.
- **Not measured:** the frame time of the glide (about 3 frames at 220 ms; the sheet's full redraw is 34 ms). The new dial was used by the owner on the real panel on 2026-12-24 (heat and cool, "all good"); which control he used was not stated.
