# 01 · Research

Findings are grouped by how well they are backed:

- **Verified** against the user's live Home Assistant 2026.6.3 (read-only calls).
- **Docs** only from published documentation (not exercised here).
- **Unverified** could not be confirmed; treat as a risk.

## 1. Home Assistant interfaces

### Discovery (mDNS): Docs

- Service type `_home-assistant._tcp.local.`; TXT fields `location_name`, `uuid`, `version`,
  `internal_url`, `external_url`. `base_url` is deprecated; `requires_api_password` is obsolete and
  must be ignored. Values over 230 bytes arrive empty.
- Prefer `internal_url`; fall back to the resolved host and port (8123, or 80 under Supervisor).
- Source: [Instance discovery](https://contributors.home-assistant.io/core/internals/instance-discovery/)

Not tested: mDNS from the Tab5. Needs a device test (ESP mDNS query over the C6 Wi-Fi link).

### WebSocket API: Verified + Docs

- Handshake **verified**: server sends `auth_required` (with `ha_version`), client sends `auth`,
  server replies `auth_ok`.
- Registry commands **verified to succeed on 2026.6.3**: `config/area_registry/list`,
  `config/floor_registry/list`, `config/device_registry/list`, `config/entity_registry/list`,
  `config/entity_registry/list_for_display`, `config/label_registry/list`.
- These registry commands are **not on the official WebSocket page** (it documents only
  `list_for_display`), so they are internal and could change. The frontend uses them, which makes
  them stable in practice. Pin behaviour with a version check and a fallback.
- `subscribe_entities` (compressed `a`/`c`/`r` diffs, inner keys `s`, `a`, `c`, `lc`, `lu`),
  `call_service` with `target`, `ping`/`pong`: **Docs**; not exercised.
- `list_for_display` filters (`entity_ids`, `include`, `exclude`) exist only from **2026.12**; older
  versions reject them. The instance here is 2026.6.3, so do not depend on them.
- Source: [WebSocket API](https://contributors.home-assistant.io/core/internals/websocket-api/)

### Payload sizes: Verified

| Call | Size | Notes |
|---|---|---|
| `area_registry/list` | 1.5 KB | 6 areas |
| `device_registry/list` | 41 KB | 55 devices |
| `entity_registry/list` | **267 KB** | 403 entries including 194 disabled |
| `entity_registry/list_for_display` | **34 KB** | 209 active entities, short keys, disabled already dropped |
| `GET /api/states` (REST) | 107 KB | 212 states; what the current firmware polls every 5 s |

Use `list_for_display` plus the device and area lists: about 76 KB total, and it never has to hold
the 267 KB list. Streaming parse with an ArduinoJson filter keeps peak RAM small.

### The data actually in this home: Verified

- 6 areas, 55 devices, **14 devices without an area**; 209 active entities.
- Of the 209 active entities, **76 are `diagnostic` or `config`** (56 + 20). Those should be hidden
  by default.
- `list_for_display` carries `di` (device id) but, on this instance, no entity-level area override,
  so the room comes from the device: `entity.area_id` if present, else `device.area_id`.
- Hue exposes every room as a *group light* (device model "Room", `entry_type: service`) in
  addition to the member lamps. Offer the group as a master toggle and keep lamps selectable.
- Duplicates exist: "Soundwave" appears three times across integrations (one unavailable).
- 10 "Hue Bridge Automation" switches are noise, not controls.

The mockup data mirrors these facts (rooms, lamp names, group lights, hidden items).

### Authentication: Verified + Docs

- Docs: OAuth-style flow with IndieAuth client validation. Access tokens last about 30 minutes,
  refresh tokens are issued per device sign-in and removed after 90 days unused, long-lived tokens
  are valid for 10 years. Sources:
  [Auth API](https://developers.home-assistant.io/docs/auth_api),
  [Authentication](https://www.home-assistant.io/docs/authentication/)
- **Verified**: `POST /auth/login_flow` with `client_id=http://tab5.local/`,
  `redirect_uri=http://tab5.local/auth_callback`, `handler=["homeassistant", null]` returns a
  `username` + `password` form. So the device can host its own login UI and exchange the result for
  tokens at `/auth/token`, with no pasted token.
- **Not completed**: the credential and token-exchange steps (needs the user's password; not
  attempted). MFA adds an extra step in the same flow and is untested.
- **Surprising, unexplored**: a start request with a *mismatched* `redirect_uri` host also returned
  the form (HTTP 200). The documentation implies it should be rejected. It may be validated later
  (at token exchange) or loosely on private-address clients. Do not rely on either behaviour;
  confirm against the exact HA version before shipping a sign-in flow.
- `GET /auth/providers` showed one provider, "Home Assistant Local".

### Unverified

- A banner on the HA authentication docs page reads "Critical security update: Update to Home
  Assistant 2026.12.2 or later". The page body fetched without it, so the banner text and its target
  could not be read. The instance runs 2026.6.3. Read the release notes.

## 2. Hardware and platform

- **Tab5**: ESP32-P4 (dual-core RISC-V 360 MHz in M5's spec, 400 MHz in some listings), 16 MB flash,
  32 MB PSRAM, 5-inch 1280×720 IPS over MIPI-DSI, ESP32-C6 companion for Wi-Fi 6 over SDIO.
  Source: [M5Stack Tab5](https://docs.m5stack.com/en/core/Tab5)
- **Two revisions.** Original units: ILI9881 panel + GT911 touch. Later units (after about Oct 2025):
  ST7123 with integrated touch. Wrong driver selection gives a lit-but-black panel or no touch.
  Source: [espp m5stack-tab5 BSP](https://components.espressif.com/components/espp/m5stack-tab5/versions/1.3.5/readme).
  Unverified here: which revision this unit is, and that M5GFX autodetects both.
- **Wi-Fi** goes through the C6. With the M5Tab5 board selected the default SDIO pins apply (no
  `WiFi.setPins` needed). Open issues report SDIO init failures on some setups:
  [arduino-esp32 #11404](https://github.com/espressif/arduino-esp32/issues/11404). Needs an on-device test.
- **Rendering.** LVGL's guidance for the P4 is full-frame double buffers in PSRAM, 64-byte draw
  buffer alignment, PPA acceleration (experimental in 9.4) and no PPA benefit in partial mode.
  A 1280×720 RGB565 frame is about 1.84 MB, so two buffers are about 3.7 MB of the 32 MB PSRAM.
  Espressif quotes about 40 fps for an 800×1280 RGB565 DSI panel; no 1280×720 or PPA on/off number
  was found, so **measure FPS on the device before committing to animation budgets**.
  Sources: [LVGL PPA](https://docs.lvgl.io/9.5/integration/chip_vendors/espressif/hardware_accelerator_ppa.html),
  [Espressif LCD application note](https://docs.espressif.com/projects/esp-techpedia/en/latest/esp-friends/advanced-development/lcd-application-note/overview.html)

## 3. Touch ergonomics

Google recommends 7–10 mm touch targets (48 dp is about 9 mm) with at least 8 dp between them.
Source: [Touch target size](https://support.google.com/accessibility/android/answer/7101858).

For the Tab5 (nominal 5", 16:9, 1280×720) that is about 110.7 mm wide, so about **11.6 px per mm**:

| Target | px |
|---|---|
| 7 mm (floor) | 81 |
| 7.6 mm (our primary rule) | 88 |
| 9 mm (48 dp) | 104 |
| 44 px (a phone-style button) | 3.8 mm |

Consequences: primary controls ≥ 88 px, whole tiles as tap targets, and the scene buttons in
the current firmware (about 73 px tall) are under the floor. The mockups still contain a
few 64–76 px controls; they are listed in the spec's "Known deviations".

Nothing found addressed wall-mounted dashboards specifically; the 88 px rule is an inference.

## 4. Existing firmware: what to carry over

Keep: PlatformIO + pioarduino setup, `extra_script.py` secrets handling pattern, 16 MB partition
table, M5Unified for hardware init. Replace: `include/config.h` (hard-coded entities), `src/ha.cpp`
(REST polling of everything), `src/ui.cpp` (immediate-mode M5GFX tiles).

## 5. Open questions

1. Does the Tab5 mDNS query work over the C6 link?
2. Real FPS with LVGL 9 + PPA at 1280×720, and how many animated tiles fit in budget.
3. Does the HA login flow accept the device `client_id` through MFA, and how does it treat the
   redirect URI at token exchange on the target HA version?
4. Which Tab5 revision is this, and is M5GFX detection reliable?
5. Where to keep the refresh token: NVS encryption needs flash-encryption or NVS-encryption setup on
   the P4; decide whether that is worth the complexity for a LAN device.
