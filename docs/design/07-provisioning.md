# 07 · Provisioning from a web page

Replaces the on-panel provisioning flow of [03-ux-spec.md](03-ux-spec.md) section 2 (seven screens, an on-screen keyboard).
The panel serves a web page; the person fills it in on a phone or computer, where paste works and a 183-character token is not
typed. Mockup (private artifact, the panel screens and the page, interactive):
<https://claude.ai/artifact/TitNpYkJa8TV9btaSCom6m> (files copied to [../../mockups/setup-from-web-page/](../../mockups/setup-from-web-page/))

Status: **M3a to M3c built** (configuration store, setup mode and page, device list and commit, start from the saved configuration; section 8). `.env` / `secrets.h` still
works in the development builds (`-DDEV_SECRETS`). Not built: the LVGL panel screens, the Settings switch and PIN, the start-up screen of section 2a (M3d).

## 1. Decisions

**Name: Gundam Tab** (G.U.N.D.A.M.: General Unified Network for Domotics & Automated Management; the expansion goes on the About
screen). Network `Gundam-Setup-XXXX`, host `gundam-XXXX.local`, `XXXX` being the last four hex digits of the radio's address. A dot
cannot be in a network or host name, hence `Gundam`. "Gundam" is a registered trademark of Sunrise and Bandai Namco: fine on a
private wall panel, to change before publishing or selling the firmware under it (one header, `include/branding.h`).

| Decision | Why |
|---|---|
| No on-panel keyboard flow in v1. `.env` / `secrets.h` stays as the developer path | The panel cannot paste, so a keyboard flow could enter Wi-Fi and the address but not the token; a browser is needed anyway. A second UI for one state machine is a second set of bugs |
| Credentials are entered in the browser, always | Paste works, and the password manager fills Wi-Fi and Home Assistant fields |
| Device picking happens in the browser during setup; the panel gets a quick show/hide screen later | The browser has the room for rooms, bulk select and renaming. Tick-lists need no typing, so they also work on the panel |
| The token can be scanned from Home Assistant's own QR code. In the browser, from a photo or a screenshot; on the panel, by camera, later | Home Assistant's "Token created" dialog shows a QR code with the token. Decoded from a screenshot: the plain token, 183 characters, nothing around it (checked on a throwaway token) |
| The page is plain http | The Home Assistant link is plain http too (no TLS in the firmware). It limits the browser to what works without a secure page: no live camera video, which is why the QR is read from a photo |
| The Wi-Fi test may drop the phone for a moment; the page reconnects by itself | With the phone on the panel's own network, the radio can change channel when the panel joins the home network |

## 2. Two modes

**Setup mode (access point).** Entered when there is no valid configuration, or from Settings > Reset setup.
- The panel starts its own WPA2 network `Gundam-Setup-XXXX` with a random password of three short words and a number (`river-lamp-fern-47`, 128 words, about 28 bits: enough for a network that exists for minutes in the owner's room, not against a long offline attack), shown
  on the screen with a QR code that joins the network, and serves the page at `http://192.168.4.1`.
- **No captive-portal pop-up.** The panel answers the phone's connectivity checks (`/hotspot-detect.html`, `/generate_204`,
  `/connecttest.txt`, `/ncsi.txt`) with the "online" answers from the first request, so joining opens nothing and the phone keeps
  the Wi-Fi. The pop-up was the first design (redirect the checks to `/`, so the page opens by itself) and it failed on an iPhone
  (tried on iOS 18.7): the pop-up is a stripped-down browser with no camera or photo picker, leaving it with Cancel makes the phone
  drop the network, and iOS only checks connectivity when it joins, so releasing it later cannot close the pop-up. The page is opened in
  a real browser instead: by a second QR code on the screen (`http://192.168.4.1/`, the Camera app opens it in Safari), or by typing the
  address. Tried on an iPhone: joining stays on the Wi-Fi, no pop-up. Android and Windows are expected to behave the same (204 and
  the Microsoft answers) and are not tried.
- A small DNS server still answers every name with the panel's address. Build flag `-DSETUP_CAPTIVE_POPUP` brings the pop-up back (the
  checks redirect to the page); the page then shows an "Open this in your browser" card first (it releases the phone and asks iOS to
  hand the address to Safari; whether iOS honours that from the pop-up is not known).
- **The screen follows the phone** (mockup boards B1, B2, then "Someone is setting up this panel"): B1 a join QR code and the name and
  password, until a phone joins the access point; B2 a second QR code for the page and the address, until a browser fetches the page; then
  the progress screen. Built as plain M5GFX drawing in `live/setup_main.cpp`; the LVGL screens are M3d.
- No PIN: reading the password off the screen is the proof of being in the room.
- The home Wi-Fi is tested with the radio in AP plus station mode.

**Setup from a computer (on the home network).** A switch in Settings, off by default, for changing things later.
- The panel is already on the home Wi-Fi; the page is served on port 80 at `http://gundam-XXXX.local` and the IP address.
- A 6-digit PIN is shown on the panel (the mockup shows 4; to change). It changes each time the switch is turned on, five wrong
  tries turn the service off, and it switches itself off after 10 minutes. A correct PIN gives a random session cookie. Built and
  tested on the device: the rules are `hacore::LanAuth` (host-tested, time and randomness injected), the server is `SetupServer::begin_lan`
  (the Wi-Fi is taken as tested and the device list is read with the saved Home Assistant details, so nothing is typed again), the panel's
  side is `live/lan_mode.h`. The switch is on the Setup tab of the Settings sheet (PIN, address, name, time left, "Being edited from a
  computer"). **The page in LAN mode** (`/api/state` says `mode: "lan"`): a sign-in card asks for the PIN (six digits, a short one is not
  counted, the wrong ones say how many tries are left, five lock the form with the reason); once signed in it skips the Wi-Fi and Home
  Assistant steps and opens at the devices, shows the time left next to the panel name, and goes back to the PIN when the session ends or
  the service turns off. Keep-my-layout is hidden there (the details are the same, so it would change nothing).
- **The `.local` name is slow on a Mac**: the panel answers only the IPv4 question, so a lookup of `gundam-XXXX.local` waits 5 s for the
  IPv6 answer (measured with curl; the panel itself answers in 70 to 100 ms by address). The Settings screen must show the address
  as well as the name.
- When the page is open the panel's own device editor says "Being edited from a computer".

**If the home Wi-Fi is gone at boot** (new router password): the panel keeps retrying and shows "Wi-Fi not reachable" with a
"Change Wi-Fi" button, which starts setup mode. It never opens its access point on its own.

## 2a. Start-up screen

Today the panel is black for 12 to 15 s on every start (Wi-Fi about 6 s, then the profile and LVGL), and a new or locked-out panel shows
nothing useful when something fails. Mockup: the five start-up boards of the artifact (each plays on its own and has a REPLAY button).

- **The same HUD as the About easter egg** (section 9a): checks on the left, G, U, N, D, A and M in the centre, bars on the right, a progress
  bar and a status line at the bottom. Plain M5GFX drawing before LVGL starts, as the setup screens are, so it costs no LVGL memory.
- **A picture behind it** (2026-12-23): a line-art Gundam head fades in alone for about a second, in dim gold (the V-fin and antennae), pale
  blue (the face) and blue (the lower half), then the screen is drawn over it and the animation's clock starts. The words are typed in
  regular; when the whole animation is done they sweep to white, heavier, with a ring of the background colour so the picture's lines pass
  behind the letters. The picture lives in `live/boot_art.h`, made by `tools/make_boot_art.py`, and is **not in git** (the artwork is not
  ours to publish): without the header the screen is flat, as before. Fonts and sizes are unchanged.
- **Every row is a real stage and ticks when that stage finishes**: display, settings (the saved configuration), radio, Wi-Fi, Home
  Assistant, profile, devices. The stage in progress shows JOINING or CONNECTING (pulsing, not blinking). The animation does not depend on
  the stages: G, U, N, D, A and M (large, bold, saturated cyan) appear in the first second and the rest of each word types in on a fixed
  timeline (about 3 s in all), on a task of its own, so a slow Wi-Fi join never freezes it. The screen is not left before the animation has
  finished. At SYSTEM READY the home screen replaces it.
- **It waits until everything is ready, with no time limit** (decided: a start of more than 10 s is fine). The panel does not open the home
  screen with a "Connecting" ribbon, as it does today, while Home Assistant is still unreachable: it stays on the failure card and opens the
  home screen when the link comes up. A panel whose Home Assistant is down for a long time therefore shows the card, not a stale dashboard.
  To check on the device: whether that is what a person wants when Home Assistant is down for hours (the clock screen does not need it).
- **A new panel** (no saved configuration) shows SETTINGS NOT FOUND, skips the network stages and hands over to the setup screens (board B1).
- **A failure stays on the same screen**: the failed row turns red or amber, the letters dim and a card says what is wrong, what the panel
  is doing and what to do. Wi-Fi and Home Assistant retry every 24 s by themselves (a bar shows the next try) and **Try now** retries at once.
  A refused token never retries and has one button, **Set up again**, which opens setup mode. When a layout is saved, step 3 of the page opens with
  **Keep my layout and save** (`/api/commit {keep:true}`: only the Wi-Fi and Home Assistant details are written, the profile is not), so "Your
  layout is kept" is true for the choice the person is offered. Reduced motion shows the end state.
- Failure to join the Wi-Fi or to sign in is also the way back into setup for a panel whose router password or token changed: today the only
  way is erasing the flash (found when a token that had passed the setup test was later deleted in Home Assistant).

Copy, reviewed with `design:ux-copy` (card title up to 45 characters, body up to 140, buttons up to 3 words, row statuses up to 10 in capitals;
the network name and the address are cut at 24 characters with an ellipsis):

| Element | Copy |
|---|---|
| Wi-Fi card | **Can't join** *name*. Check that the router is on and in range. If you changed the Wi-Fi password, choose Set up again. The panel keeps trying. Buttons: **Try now**, Set up again. Note: Trying again every 24 s |
| Home Assistant card | **No answer from** *address*. The Wi-Fi works, but Home Assistant didn't answer. Check that it's running. The panel keeps trying and your layout is kept. Buttons: **Try now**, Set up again. Note: Address changed? Set up again. |
| Token card | **Home Assistant refused the token**. That token was deleted or replaced. Create a new long-lived token in your profile, then choose Set up again. Your layout is kept. Button: **Set up again**. Note: Takes about two minutes |
| Row statuses | JOINING, CONNECTING, SIGNING IN, NOT FOUND (settings), NOT JOINED, NO ANSWER, REFUSED, SKIPPED, WAITING (blocked by an earlier failure) |
| Bottom line | STARTING; SYSTEM READY, OPENING HOME SCREEN; WI-FI NOT JOINED, TRYING AGAIN; HOME ASSISTANT: NO ANSWER, TRYING AGAIN; TOKEN REFUSED, NEEDS A NEW TOKEN; NEW PANEL, OPENING SETUP |

Notes from the review: use "token" and "Home Assistant" as on the setup page; "OFFLINE" and "sign-in" were dropped because the first claims more than
the panel knows and the second is not the page's word; hints and notes are 22 px or larger for reading from 1 to 2 m; the status words
will not fit in 10 capitals in German or French.

## 3. The page

Four steps, one column, works from a phone to a desktop (mockup artboards 5 to 7):

1. **Wi-Fi.** Nearby networks from the panel's scan, name and password fields, Show. 2.4 GHz networks only (the radio is an
   ESP32-C6; to confirm on the device).
2. **Home Assistant.** Address (http only) and token. Paste, or "Scan the QR code from a photo": a file picker (camera or
   screenshot) decoded in the browser with a small JavaScript decoder served from the panel; nothing is uploaded. "Test
   connection" runs on the panel and answers with the Home Assistant version and the counts, `bad_token` or `unreachable`.
   Continue stays disabled until the test passes.
3. **Devices.** Rooms from the Home Assistant areas, items pre-ticked by the suggestion rules (`lib/hacore/src/selection.cpp`),
   Select all and Clear per room, a count, and a line for what was left out (diagnostics, unavailable devices, trackers).
4. **Finish.** Panel name, start screen (Home or Clock), dim timer, a summary, **Save and start**. Then the page says the panel is
   restarting, and where to find the switch for later.

Copy for the error states is in the mockup; run it through `design:ux-copy` before building.

## 4. HTTP interface (draft)

JSON over http. All of it is served by the panel; in LAN mode every call needs the session cookie.

| Call | Does |
|---|---|
| `GET /` | The page: one gzipped HTML, CSS and JS file embedded in flash, with the QR decoder |
| `GET /api/state` | Panel name, mode, which steps are done, the profile generation |
| `GET /api/networks` | Wi-Fi scan: name, signal bars, locked. Cached from one scan at start-up; `?rescan=1` scans again (about 4 s, during which the one-thread web server answers nobody else). The first design cached it because scanning with a phone connected was believed to move the radio off the access point's channel; the test in section 7a did not show that. The page's **Scan again** button sends `?rescan=1` (fixed 2026-12-25: it used to re-read the cache only; the owner reported "scan works" from his phone on the panel's own Wi-Fi), disables itself and says "Scanning… This takes about 5 seconds" while it waits |
| `POST /api/wifi` `{ssid, pass}` | Starts a join test. The reply (`{"state":"joining"}`) goes out first and the radio is moved afterwards, so the page always gets it |
| `GET /api/wifi/status` | `joining`, `ok` (address, signal bars), `bad_password` (ESP-IDF reasons 14, 15, 202, 204), `not_found` (201, 211 to 213), `timeout` (20 s). Reasons 201 and 202 seen on the device. The page polls it and retries for 20 s if the phone's connection drops |
| `POST /api/ha/test` `{url, token}` | Connects, authenticates, counts areas, devices and entities: `{ok, version, areas, devices, entities}` or `{ok:false, error: bad_token \| unreachable \| not_ha}`. A bad address or token is `400` with the codes of `setup_api`; `409 no_wifi` when the Wi-Fi step has not passed. `not_ha` means something answered but would not speak WebSocket; no answer at all is `unreachable`. The panel waits for the answer, up to 20 s, and answers other visitors' DNS meanwhile but not their web requests |
| `POST /api/login` `{pin}` | LAN mode only. A correct PIN answers `{ok:true}` and sets the cookie `gundam_sid` (32 hex digits, `HttpOnly; SameSite=Strict`, `Max-Age` of what is left of the 10 minutes). `400 pin_format` for anything but six digits (a typing mistake, not counted), `401 wrong_pin {tries_left}`, `423 too_many_tries` (the fifth wrong one: the service is now off, whatever PIN follows), `409 lan_off`. Sessions: the last four stay signed in. In LAN mode every call but the page, `/qr.js`, `/api/state` and this one answers `401 {"error":"login"}` without a session; `/api/state` then carries `signed_in` and `seconds_left`. `/api/wifi` and `/api/networks` answer `409 lan_wifi` there: joining or scanning would move the radio the panel is running on |
| `GET /api/devices` | `{rooms:[{id,name}], items:[{id,name,room,type,unavailable}], left_out, generation}`, from the registries and states of the last successful test (`409 no_ha` before one). Only what the suggestion rules keep is listed, and the page ticks all of it; `left_out` counts the rest. `rooms` has only the areas that hold a listed item, with "Whole home" (`_none`) last. `generation` is that of the saved profile, 0 when there is none |
| `POST /api/commit` `{keep:true}` | "Keep my devices and layout", offered when `/api/devices` reports a saved `generation`: saves only the tested Wi-Fi and Home Assistant details and never writes the profile. `409 no_profile` when none is saved (or it is damaged); a profile from newer firmware is kept as it is. Same `no_wifi`, `no_ha` and `save_failed` answers, same restart |
| `POST /api/commit` `{selection, name, start, dim_after_s, base_generation}` | Saves the configuration, then the profile; replies `{ok:true}`, and 1.5 s later the panel restarts into normal mode. **It carries no Wi-Fi or Home Assistant details**: the panel saves the network and the address and token it has just tested and holds in RAM, so a commit cannot store something that was never tried (and the token is not sent twice). Changing the network clears them, so Home Assistant has to be tested again. `409 no_wifi` or `no_ha` when nothing is tested; `409 changed_elsewhere` when `base_generation` is not that of the saved profile (nothing is written); `409 newer_firmware` when the saved profile is from newer firmware; `500 save_failed`. A second tap after a save answers `ok` again |

The configuration goes first: if the second write fails the panel still starts, and builds a default profile from Home Assistant as a
panel with no profile does today; the other order would leave a profile that no start can use. A save over a profile that is
missing or unreadable goes ahead whatever `base_generation` says: there is nothing to overwrite.

Validation (host-tested): network name 1 to 32 bytes; password empty or 8 to 63; the address parsed by `parse_ha_url` and not
https; the token printable ASCII, 20 to 2048 characters; the selection only of ids that `/api/devices` offered.

## 5. Storage

- A new **configuration** file (Wi-Fi name and password, Home Assistant address and token; the panel name stays in the profile) next to the profile,
  using the same two-slot, CRC and generation scheme as `profile_store` (a power cut during a save leaves the older copy). The
  scheme is generalised once (`slot_store.*`), with a different magic string per file.
- It is separate from the profile on purpose: editing devices never rewrites the secrets, and the profile stays free of them.
- It is in LittleFS, **not encrypted** (no flash encryption or NVS encryption in this build). Anyone with the panel and a USB
  cable can read it. Stated limit; the token is revocable in Home Assistant.
- The token is never sent back to a page. `GET /api/state` says only that one is saved and the last four characters.
- `secrets.h` overrides the saved configuration only in builds with `-DDEV_SECRETS`.

## 6. Code

| Part | Where | Tests |
|---|---|---|
| Configuration type, JSON, two-slot store | `lib/hacore/src/device_config.*` (pure C++; not `config.h`, which `include/` already has) | host: round trip, power cut at each step, too new, corrupt |
| Request validation, response bodies, setup state machine, PIN and lockout | `lib/hacore/src/setup_api.*`, `setup_flow.*` (pure C++) | host: every rejected input, lockout |
| The device list, the profile a commit builds, the commit itself, `PrefixStorage` | `lib/hacore/src/device_list.*`, `commit.*` | host: what is offered, the order of the two writes, a refused write at each step, a stale or newer profile, a power cut between the two |
| Access point, DNS, web server (Arduino `WebServer`, `DNSServer`, `ESPmDNS` are in the framework), the routes | `lib/hows/src/setup_server.*` | on the device, from a script against LAN mode |
| The page | `assets/web/` (source), generated gzipped header | the QR decoder on a generated test image |
| Panel screens: setup mode, progress, Settings switch and PIN | `live/setup_ui.cpp` | self-test, photographed |
| Names: product name, access point prefix, host name prefix | `include/branding.h`, one place | |

The registry fetch moves out of `live/provision.h` into a function both the first-boot fallback and `/api/devices` call. It used
to run before LVGL started to keep the heap clear; the JSON is now in PSRAM (06-performance.md items 7 to 9), so it can run with
the panel up. To measure, not assumed.

## 7. Memory and speed

Measured on the device (`env:setuptest`, no LVGL, no Home Assistant client, JSON and `new` in PSRAM), M3b:

| | Internal RAM free |
|---|---|
| Boot | 524 KB |
| Access point, DNS, web server, one scan | 450 KB (the radio in AP+STA mode and the server cost about 75 KB) |
| Joined the home network too | 449 KB |
| Low point during a Home Assistant test (registries fetched) | 389 KB (the test costs about 60 KB at its peak) |

Setup mode never runs beside LVGL, so the numbers above are not the ones that matter for LAN mode, which runs beside the Home Assistant
client and the home screen. **Measured** (a throwaway probe, not kept: the web server on port 80 plus one full Home Assistant test, registries and
222 states, run beside LVGL and the live client, on the self-test build that walks every room; internal heap):

| | Free | Low point since boot |
|---|---|---|
| Before the probe (live, rooms walked by the self-test) | 234 KB | 209 KB |
| Web server started | 233 KB (about 1 KB) | 209 KB |
| One Home Assistant test, 222 states, 1.2 s | 231 KB | 209 KB (no new low) |
| After five page requests | 230 KB | 209 KB |

The test's data goes to PSRAM (about 170 KB of it), not the internal heap. On the normal build with the clock screen the low point went from 220 to 210 KB
over the same steps. LAN mode therefore costs about 10 KB of internal heap at most and the low point stays near 210 KB against the budget of
150 KB. Not measured: a browser holding several connections open at once (the page opens up to six), and a long session (a leak would show as
the low point drifting down over hours). The page is 13.5 KB, 4.9 KB gzipped, in flash.

## 7a. Access point and station at once (checked 2026-12-25)

A throwaway test, `env:apsta` (`probe/apsta_test.cpp`, serial log only, no address, name or token printed), run on the panel with one iPhone as the phone.

| Question | Result |
|---|---|
| Does the radio run the access point and a joined station together? | **Yes.** Mode `WIFI_AP_STA`; the station joined the home network in 3.4 s at about -57 dBm. 30 requests to Home Assistant over the station in 150 s, then about 60 more with a phone on the access point: all answered (HTTP 401 without a token, which proves the path), 18 to 132 ms, none failed |
| Do both share one channel? | **Yes, one radio, one channel.** The access point started on channel 1 and moved to 4, the home network's channel, when the station joined. That is why a phone on the setup network can drop for a moment when the panel joins the home Wi-Fi, and the page already reconnects by itself |
| Can a phone use the access point while the station is joined? | **Yes.** 10 requests to `/ping` from the phone (192.168.4.2) answered while the home-network requests carried on |
| Does a scan with both up disturb anything? | **No.** Five scans asked for by the phone: 17 to 26 networks in 3.7 to 4.5 s, the station stayed joined, the channel stayed 4, the phone stayed connected and received each reply |
| Does a scan with the access point alone (no home network joined, channel 1, the state the setup page is in) disturb the phone? | **Not in this test.** Five scans: 21 to 25 networks in about 4 s, the channel stayed 1, the phone stayed connected and received each reply (the log line said "DROPPED" for the station, which only meant "not joined", by design in that build) |

What this does not show: one phone (an iPhone), one radio environment, scans of about 4 s. It does not explain what was seen when the start-up scan was first made a cache; that observation was not recorded with enough detail to repeat. The web server handles one request at a time, so a scan holds up the page's other calls for about 4 s. Not tested: a scan in LAN mode (the panel alone on the home network, no access point), where the page already answers `409 lan_wifi`, and the effect of a scan on a Home Assistant session that is running.

## 8. Milestones

| | What | Done when |
|---|---|---|
| M3a | Configuration store and request validation, host-tested | tests pass, power-cut matrix included |
| M3b | Access point, captive portal, the page with steps 1 and 2 (Wi-Fi, Home Assistant, test) | a phone joins, the page opens, the token is tested. **Done on an iPhone** (join, no pop-up, page in a browser, QR from a screenshot, Test connection; the Wi-Fi join and the Home Assistant test were also checked from a computer). The panel screens B1 and B2 were run with the phone on 2026-12-22 (owner: "it worked up to saving token") |
| M3c | `/api/devices`, `/api/commit`, steps 3 and 4, boot from the saved configuration | a fresh panel reaches the home screen with no `.env`. Host tests and curl against the device (`env:setuptest`, files under `t.`) done; `env:panel` (no secrets in the binary, files under `p.`) is the phone test: the owner ran the setup flow on the panel and on `env:setuptest` on 2026-12-22 and 2026-12-23 (a save that came back to the setup page the first time was fixed; the setup page after the copy review: "it worked") |
| M3d | Start-up screen with its failure cards (section 2a), Set up again, panel screens, Settings switch, PIN | photographed on the panel; a panel with a deleted token and one with the router off each reach their card and a way back; self-test covers the switch |
| M3e | QR from a photo in the page | a photo of the real dialog fills the token |
| M3f | Manage devices on the panel (show/hide, stale save refused) | **Built 2026-12-23** (Settings > Devices; the stale-save refusal is host-tested); not yet tried: edit on both sides with a real computer edit, and the restart after Save |
| M3g | Camera spike (`env:camtest`), then the scan screen | **Spike done 2026-12-23, scan screen built 2026-12-24** (start-up card > Scan new token; section 9): read, check with Home Assistant, save, restart, cancel by touch and the 45 s timeout all seen on the panel. The owner also tried several laptop-screen brightnesses (2026-12-24): each try either read or did not read, and the "too dark" card never appeared. Not done: the Settings entry, the formal 8 of 10 count, a phone screen, a dim room |
| M6 part | Factory reset (Settings > Setup > Erase everything) | built 2026-12-23; the panel returns to the setup mode; not yet run on the wall panel |
| M7 | About page and the boot easter egg | **Built, seen on the panel by screenshot** (2026-12-23): tapping Version seven times plays the sequence in section 9a. The owner played it by hand on 2026-12-24 and reported on 2026-12-25 that he had checked it (no detail) |

## 9. Camera: spike done (2026-12-23), scan screen built (2026-12-24)

The Tab5's front camera is an **SC202CS** (the espp and esp-bsp board packages say so; some M5Stack pages say SC2356), MIPI-CSI, 1280x720, about 4 frames
a second. The prebuilt Arduino libraries already contain `esp_video` and the SC202CS driver, so no custom IDF build was needed. `env:camtest`
(`camtest/main.cpp`) runs it: live grey preview, a decoder on its own task, counters, and on a read it freezes on the decoded frame with brackets round the code.

**How the camera is brought up** (all in `camtest/main.cpp`):
- Power: pin 6 of the PI4IOE5V6408 at 0x43 (M5Unified's `getIOExpander(0)`) to output, high; 100 ms.
- M5Unified owns the shared internal I2C bus (SDA 31, SCL 32). `M5.In_I2C.release()` hands it over, and `esp_video_init` opens its own SCCB on the same pins.
  The touch panel and the clock are therefore **not usable while the camera runs**. A real scan screen has to take the bus back afterwards (`In_I2C.begin()`).
- The format to ask for is **RGB565** (the ISP's default). The YUV420 format showed a doubled, checkered picture in the luminance plane; raw Bayer was too dark.
  Luminance for the decoder is the green channel.
- The sensor is mounted **upside down** relative to the panel: rotate the preview 180 degrees (a rotation, not a mirror). The decoder does not care.
- Two frames in flight is enough; more only add lag. The exposure follows the brightest thing in view, so a lit screen in a dark room leaves the rest dark: brighten the preview, not the decoder's input.

**Decoder: quirc failed, ZXing-cpp works.**
- quirc 1.2 read a plain test code (59 modules, no logo) 6 times in 7 tries, but on the real code Home Assistant shows for a new token it read 2 in 19 tries, then 0 in 18 with the page
  zoomed to 250 %. Every failure was "ECC failure": the code was found, the data could not be recovered. That code is version 13 (69 x 69) with the Home Assistant shield
  **logo in the middle**, which uses up part of the error correction. Upscaling, sharpening, blurring and more regions did not help.
- Apple's own detector read the same saved camera frame, so the picture was good enough (about 7 camera pixels per module at 20 to 40 cm).
- **ZXing-cpp 3.2.2** (Apache-2.0, QR reader only, vendored unmodified in `lib/zxing/src/`) read the real code on every frame in which it was in view: 41 of 41 frames with a code, 0 not readable,
  the full 183-character token with the same checksum every time, and no wrong read: over 160 reads in four runs, the checksum was the same within each run. It reads on the first decoded frame once the code is steady.
- Cost: about 0.7 s a frame with a code in view, up to 1.5 s on an empty scene (tryHarder), on core 0; the preview keeps the camera's pace. About 1.35 MB of flash for the spike.

**Not shown.** The original bar (8 of 10 separate tries within 5 s at 20 to 40 cm) was not measured cleanly: the tries could not be counted from the log, because a try in which the
camera never finds the code leaves no trace, and a brightness-based try counter was unreliable. What was seen: every frame with the code in view was read; a hold in which nothing read happened once, when the
panel was probably too close or the code cut off. Not tried: a phone screen, a dim room, a code on paper. The owner tried several laptop-screen brightnesses on 2026-12-24 (see section 9): every try read or did not read, with no wrong read reported.

**The scan screen (built 2026-12-24, `live/scan_token.h`, flow in `scan_new_token()` of `live/home_main.cpp`).** Screens and copy: [03-ux-spec.md](03-ux-spec.md) "Scan a new token on the panel"; mockups: <https://claude.ai/artifact/Xvo5uPcjn2H6cRYXRrVWKn> (files copied to [../../mockups/provisioning-stages/](../../mockups/provisioning-stages/); private).
- **Entry:** the **Scan new token** button of the token-refused card. It starts with a "get the token ready" screen (touch works), then the camera.
- **Decoding:** ZXing-cpp from `lib/zxing/` (moved there from `camtest/`; `env:camtest` now uses the same copy). The decoder runs on core 0 in its own task; the picture is composed in a sprite so overlays do not flicker.
- **The token is checked before it is saved:** `fetch_registries` with the scanned token; only on success `hacore::replace_token` writes it (`lib/hacore/src/token.cpp`, host-tested: 6 cases, the whole suite is 320). Wi-Fi, address and layout are untouched.
- **Every exit restarts the panel.** `esp_video` cannot be shut down in this IDF and M5Unified's touch is gone once the camera has the I2C bus.
- **Cancel** is read from the touch controller's interrupt pin (GPIO 23): any touch pulls it low. It arms after the pin has been high for 0.6 s. First try failed: the tap on **Start camera** left the pin low (an unread report), so the intro screen now waits for the finger to lift and reads the controller until it is quiet (300 ms) before the camera starts. Seen working after that.
- **Seen on the panel (debug builds with `-DBOOT_FAKE=3`, which fakes a refused token on every boot; `-DSCAN_AUTOSTART` skips the intro):** a real token read, accepted and saved (several times; each one wrote the same new token over itself), a fake code refused by Home Assistant, a Wi-Fi code reported as not a token, the 45 s timeout, cancel by touch, the button flash. The person confirmed the button flash; **not looked at**: overlap or clipping on every screen, the result cards other than by the log.
- **Not built or not tried:** a Settings > Setup entry; the camera while the setup access point is up; the NoCamera card; "Back" on the intro screen; reading from a phone screen, a dim room; the formal 8 of 10 count. The owner varied his laptop's brightness (2026-12-24) and never saw the "too dark" card, so that card has not been seen on the panel.
- **Accessibility (checked by calculation, not with a person):** all text 6.7:1 or better on the panel's dark colours, the button edge 4.1:1, buttons 72 px, state never by colour alone (tick, cross, number), no flashing (the press flash is once, 150 ms), the spinner stops after 5 s. The 45 s limit and the 6 to 8 s result cards cannot be extended; the countdown is always shown and **Scan new token** can be tried again.
The photo path in the browser stays as the other way.

## 9a. About page and boot easter egg

An About page in Settings: name, version, build, panel name and address, Wi-Fi, Home Assistant link, free memory, licence (GPL-3.0).
Tapping the Version row seven times, with no hint, plays a boot sequence in the style of a mobile-suit start-up HUD (original
artwork, nothing taken from the anime); a tap or Close returns to About. Mockup: the last panel artboard of the artifact above.
- Left: system checks ticking to OK (CPU, PSRAM, display, PPA, radio, profile generation, Home Assistant link, entity and room
  counts), from live readings in the firmware.
- Centre: G, U, N, D, A and M appear first, down the column and together with the checks and the readout bars (about 0.3 to
  1.0 s). Then each line is filled in, one letter at a time, fast, from the left (0.05 s a letter, 0.7 s a line, from 1.7 s):
  General, Unified, Network, Domotics, Automated, Management. The full expansion, General Unified Network for Domotics &
  Automated Management, appears under it.
- Right: readout bars (heap, PSRAM, link, render time; **core load is not built**, nothing measures it); bottom: a progress bar and SYSTEM READY, at about 7 s.
  The Gundam head used on the start-up screen fades in alone first when the picture file is present on the build machine.
- **As built:** no Close button; a tap anywhere closes it. The About tab is two cards plus the licence and the expanded name (see 03 "Settings sheet layout").
- With reduced motion on, everything is shown at once.
- Built with LVGL animations on objects that already exist; it costs nothing in normal use.

## 10. Not decided

- https for Home Assistant (needs TLS in the firmware).
- Whether the session cookie is enough for the LAN mode on a network with other people on it.
- A time limit on the setup access point (it stays up until someone finishes or cancels).
