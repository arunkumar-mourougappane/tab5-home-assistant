# 02 · Architecture

Goal: nothing about the home is compiled in. The device discovers Home Assistant, signs in, reads
registries, lets the user choose, saves a profile, then subscribes only to what was chosen.

```
 mDNS ──▶ Sign-in ──▶ Registries ──▶ Selection ──▶ profile.json ──▶ Live state ──▶ UI
 (find)   (tokens)    (areas,        (provisioning   (LittleFS)       (subscribe_     (LVGL)
                       devices,       UI)                              entities)
                       entities)                                          ▲
                                                           call_service ◀─┘ intents from UI
```

One direction of dependency: **net → ha client → model/profile → ui**. The UI never touches the
network; it reads a model and posts intents.

## 1. Home Assistant client

### Transport: WebSocket, not REST polling

The current firmware polls `GET /api/states` (107 KB) every 5 s and parses all 212 entities. Replace
with one WebSocket (`ws://<host>:8123/api/websocket`):

1. `auth_required` → send `{"type":"auth","access_token":…}` → `auth_ok`.
2. Provisioning only: `config/area_registry/list`, `config/device_registry/list`,
   `config/entity_registry/list_for_display` (about 76 KB combined).
3. Runtime: `subscribe_entities` with `entity_ids` = the profile's selection. Apply `a`/`c`/`r`
   diffs to the model.
4. Intents: `call_service` with `target: {entity_id}`; the UI updates when the state echo arrives,
   which keeps the display honest if a call fails.
5. Keepalive: `ping` every 20 s; reconnect with exponential backoff (1, 2, 4, … 30 s). Re-subscribe
   after reconnect and re-fetch states.

Library: neither `esp_websocket_client` (not in the pioarduino P4 build) nor `links2004/WebSockets` (closes the
connection on any frame over 15 KB, and HA sends the 41 KB device registry as one frame). `lib/hows` is a small client
over an Arduino `Client` with a tested frame codec in `lib/hacore/src/wsframe.*`.
Parse with ArduinoJson 7 using filters. Registry payloads are streamed and filtered so only needed
fields are held.

### Version tolerance

- Check `ha_version` from `auth_required`. Do not use `list_for_display` filters before 2026.12.
- The registry list commands are internal. Wrap them behind one `RegistryLoader`; on an unexpected
  error fall back to REST `/api/states` + `/api/config` and a flat (no rooms) selection, and say so.

### Authentication

Preferred: the device runs HA's login flow itself.

1. `POST /auth/login_flow` `{client_id, handler:["homeassistant",null], redirect_uri}` →
   `flow_id` + form schema (verified on 2026.6.3).
2. `POST /auth/login_flow/<flow_id>` with `username`/`password`; an MFA step may follow.
3. Result carries an authorization code; `POST /auth/token` (`grant_type=authorization_code`)
   returns access + refresh tokens.
4. Store the **refresh token** and base URL in NVS. Refresh the access token before its 30-minute
   expiry; on `auth_invalid`, fall back to the sign-in screen.

Client id: use a stable URL-form id such as `http://tab5-<chipid>.local/`. See the redirect-URI
caveat in [01-research.md](01-research.md); verify on the target HA version.

Alternatives, in the UI as tabs: phone hand-off (device serves a small page on the LAN, user signs in
on their phone) and a pasted long-lived token (advanced). Never store the username or password.

## 2. Data model

```cpp
enum class Kind { Light, Plug, Media, Fan, Humidifier, Vacuum, Door, Scene, Other };

struct Entity {            // runtime, one per selected entity
  String id;               // "light.kitchen_kitchen_1"
  String name;             // friendly name
  Kind   kind;
  String roomId;           // "" = no room
  bool   available;        // state != "unavailable"
  // typed state, filled from compressed diffs
  union { LightState light; MediaState media; FanState fan; /* … */ };
};

struct Room { String id, name, icon; uint8_t order; };
```

Registry snapshot (provisioning only, freed after the profile is saved):

```
area:    {area_id, name, floor_id}
device:  {id, name, name_by_user, area_id, manufacturer, model, entry_type}
entity:  from list_for_display {ei: entity_id, di: device_id, en: name, ec: category, pl: platform, ...}
```

Joins (verified on the real instance):

- `room(entity)` = `entity.area_id` if present, else `device(entity.di).area_id`, else none.
- `kind(entity)` from the domain: `light` → Light (plug models → Plug), `media_player` → Media,
  `fan` → Fan, `humidifier` → Humidifier, `vacuum` → Vacuum, `binary_sensor` with device class
  `door`/`opening` → Door, `scene` → Scene.
- Hide by default: `ec` is config or diagnostic (76 of 209 here); duplicates (same device name
  across integrations); `entry_type: service` devices that are not Room groups.
- Hue "Room" groups: mark as `group`; offer as a room master toggle and keep member lamps selectable.

## 3. Profile (LittleFS `/profile.json`)

```json
{
  "v": 1,
  "panel": { "name": "Tab5 Kitchen", "start": "home", "dim_after_s": 60, "motion": "full", "brightness": 80 },
  "ha":    { "url": "http://192.168.1.18:8123", "uuid": "…c4f2" },
  "rooms": [
    { "id": "living_room", "name": "Living Room", "icon": "living" },
    { "id": "_none",       "name": "Whole home",  "icon": "home" }
  ],
  "entities": [
    { "id": "light.dinning_table_side", "room": "living_room", "kind": "light", "name": "Dinning table side" },
    { "id": "scene.living_room_living_room_relax", "room": "living_room", "kind": "scene", "name": "Relax" }
  ],
  "favourite_scenes": ["scene.living_room_living_room_relax"],
  "hidden": []
}
```

- Names and rooms are copied at selection time and used for the first paint; the live registry can
  refresh them on "Manage devices".
- Secrets are **not** in the profile: NVS holds Wi-Fi, base URL, refresh token.
- A schema version `v` allows migration; unknown fields are preserved.

Why not recompute from HA at every boot? Boot should show the dashboard in under 2 seconds without
waiting for three registry calls, and it must work for the "HA is down" case (show last-known layout,
mark unavailable).

## 4. Firmware modules

Proposed layout (replaces `ha.cpp`, `ui.cpp`, `config.h`):

```
src/
  main.cpp                 setup/loop, task wiring
  net/wifi_manager.*       join, reconnect, RSSI; scan for provisioning
  net/mdns_discovery.*     _home-assistant._tcp browse
  ha/ws_client.*           socket, auth, reconnect/backoff, ping
  ha/auth.*                login_flow, token exchange/refresh
  ha/registry.*            area/device/entity loaders + joins
  ha/model.*               Entity store, diff application, change notifications
  ha/intents.*             queue of call_service requests
  app/profile.*            load/save/migrate profile.json
  app/settings.*           NVS: Wi-Fi, token, display prefs
  ui/theme.*               colours, fonts, sizes (tokens from the spec)
  ui/lv_port.*             display + touch + draw buffers (PSRAM, 64-byte aligned)
  ui/provision/*.cpp       one file per step
  ui/dashboard/*.cpp       home, rooms, room, devices, settings
  ui/widgets/*.cpp         tile, room_card, sheet, keyboard, banner, slider row
```

### Threading

- **Core 0**: Wi-Fi/network task, WebSocket client, registry loading, JSON parsing.
- **Core 1**: LVGL task (`lv_timer_handler`) and touch. Cross-thread access is only through
  `lv_lock()`/`lv_unlock()` and a small event queue: the model posts "entity X changed", the UI
  updates the bound widgets.
- Intents flow the other way: UI → queue → network task → `call_service`.

### Memory (32 MB PSRAM, about 512 KB internal)

| Item | Size |
|---|---|
| Draw buffers | **Measured:** two 1280×72 RGB565 strips (LVGL partial mode) in internal RAM, 360 KB; the full-frame PSRAM buffers first assumed here are not needed. About 167 KB internal heap is left after them, so a sheet (up to 56 KB) must be freed when closed. |
| Registry snapshot while choosing | about 76 KB JSON, parsed and filtered |
| Live model (about 40 entities) | tens of KB |
| LVGL heap | configure 1–2 MB in PSRAM |
| Fonts | generated bitmap fonts in flash, about 0.8 MB estimated, not PSRAM; sizes, weights and glyph set in [04-fonts.md](04-fonts.md) |

Keep stacks for the network task at 16 KB or more (TLS and JSON), as in the current worker.

## 5. UI toolkit decision

| Option | For | Against |
|---|---|---|
| **LVGL 9 on Arduino** (recommended start) | Keeps current PlatformIO setup; widgets, animation, themes, keyboard; M5GFX can act as the flush target | No PPA unless wired manually; expect to tune |
| LVGL 9 on ESP-IDF with esp_lvgl_port | Best P4 support (PPA, DMA2D, double-buffered DSI) | Leaves Arduino; bigger migration |
| Stay on M5GFX | No new dependency | You rebuild layout, animation, keyboard, scrolling by hand |

**Resolved (M0, measured on the Tab5):** LVGL 9.6 on Arduino, partial render mode, no PPA (the flush later moved to the PPA, see
[06-performance.md](06-performance.md)). Idle about 97 fps;
sheet controls 78 to 100 fps; the flush (28 MB/s, about 66 ms per full frame) is the limit, so full-screen
motion and blurred shadows are out. The full numbers and the rules that follow from them are in
[05-implementation-map.md §6](05-implementation-map.md). The motion budget of 30 fps holds for everything the
design now uses.

## 6. Milestones

| # | Deliverable | Done when |
|---|---|---|
| M0 | Spike: LVGL on Tab5, tile grid, FPS numbers | **Done.** FPS recorded, toolkit decided (see §5) |
| M1 | WebSocket client + auth + registry dump to serial | Prints areas, devices, entities for the real HA |
| M2 | Profile + NVS + registry joins + suggestion rules | Unit-testable on host (`pio test -e native`) |
| M3 | Provisioning UI (Wi-Fi, discovery, sign-in, scan, choose, finish) | Fresh device reaches a saved profile |
| M4 | Dashboard (home, rooms, devices, sheets, edit, settings) driven by profile and live state | Toggling a lamp works end to end |
| M5 | Motion, ambient mode, offline/reconnect handling, alerts | Matches the motion table, survives HA restart |
| M6 | Hardening: token refresh, factory reset, OTA, soak test | 24 h run without leak or reconnect storm |

M2's join and suggestion logic is pure C++ with no Arduino dependency. Put it in `lib/` so it runs
under the native test environment against the saved registry JSON from this research.

## 7. Risks

1. LVGL performance at 1280×720 on the P4 is unmeasured (M0).
2. Wi-Fi through the C6 has open SDIO issues; keep reconnect logic defensive and surface state. (Probe: station mode joined in 4.6 to 6 s and held a 60 s session. Reconnect is untested.)
3. Registry commands are internal; guard with version checks and a REST fallback.
4. Refresh token at rest: decide on NVS encryption versus accepting plain NVS on a LAN device.
5. Two Tab5 hardware revisions; test on the unit you actually have.
