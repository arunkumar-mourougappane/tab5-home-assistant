# 03 · UX spec

Reference implementation of every screen below: the interactive mockups (see the
[README](README.md)). Sizes are device pixels on the 1280×720 panel (1 px in the mockup = 1 px on
the device).

## 1. Principles

1. **Nothing hard-coded.** Rooms, devices and types come from Home Assistant.
2. **Glanceable.** From across the room you can tell what is on, playing or open: colour and motion
   carry state, text confirms it.
3. **Big, forgiving targets.** Primary controls at least 88 px; whole tiles are the tap target.
4. **Honest connectivity.** Always show whether data is live; controls pause visibly when HA or
   Wi-Fi is gone.

## 2. Provisioning flow

> Superseded: provisioning is now done from a web page served by the panel, see [07-provisioning.md](07-provisioning.md). The steps below are kept for the suggestion rules and the device-picking layout, which the page reuses; the on-screen keyboard flow is dropped.

Seven steps in a left stepper; the content area changes, the stepper never moves.

| Step | Screen | Behaviour | Failure path |
|---|---|---|---|
| 1 Welcome | Title, time estimate, "Get started" | First boot or factory reset | n/a |
| 2 Wi-Fi | Scanned networks with signal bars and lock icon; password on the on-screen keyboard; show/hide password; Join enabled at 8+ characters | Open networks join directly; success shows IP and RSSI | "Wrong password" vs "Can't reach network"; typed password is kept |
| 3 Home Assistant | mDNS radar animation, then found instances (name, URL, version); "Enter an address" fallback | One tap selects; Continue enabled once chosen | "No Home Assistant found" with Search again and manual entry |
| 4 Sign in | Tabs: Username & password, Use my phone (QR + short code), Access token | Keyboard lifts the form so fields and the Sign in button stay visible; success explains the revocable session | Wrong login; MFA step; unreachable |
| 5 Scan | Counters for areas, devices, entities, then "sorting" | Automatic; Continue when complete; notes how many disabled entities were ignored | Partial data: continue and retry in the background |
| 6 Devices | Room rail with selected/total counts; sections by type with Select all/Clear; large checkable cards; "Show hidden items" toggle; footer count; Reset to suggested | Suggested set is pre-selected; noise (diagnostic, config, trackers, automation switches) hidden; offline devices shown unchecked with an "Offline" tag; room groups tagged "Group" | Empty home: explain and offer Retry |
| 7 Finish | Panel name, start screen (Home or Rooms), dim timer | Open dashboard | Profile save failure: run from RAM, warn once |

### Scan a new token on the panel (built 2026-12-24)

Entry: **Scan new token** on the start-up card "Home Assistant refused the token" (stacked above **Set up again**). A Settings > Setup entry is not built (it would
need a restart into a scan mode, since the camera cannot be shut down). Mockups: boards C1 to C12 of <https://claude.ai/artifact/Xvo5uPcjn2H6cRYXRrVWKn> (private; files copied to [../../mockups/provisioning-stages/](../../mockups/provisioning-stages/)); the firmware is `live/scan_token.h`.

**Screens** (plain M5GFX drawing like the start-up screen, 1280 x 720):
1. **Get the token ready on your computer** (touch works): three numbered steps (open your profile, create a long-lived token named Gundam Tab, leave the Token created window open),
   a note that the touch screen stops while the camera is on, buttons **Start camera** and **Back** (72 px, they light up for 150 ms when touched).
2. **Scan a new token**: heading and two lines ("Show the token's QR code on your computer." / "Hold the panel 20 to 40 cm away, whole code in the picture, steady."), the camera picture 960 x 540
   with white viewfinder corners, a four-step list on the right (Show the code, Read the code, Check with Home Assistant, Save the token; done = green tick, active = cyan number, failed = red cross,
   so state is never colour alone), a countdown ring (45 s) and a **Cancel** button. Touching anywhere cancels: with the camera on the touch controller cannot give a position, only a signal on its interrupt pin.
3. **Code read**: the picture freezes on the frame that was read, with green brackets round the code and a green bar "Code read", for 1.4 s.
4. **A code that isn't a token** (a Wi-Fi code, a web link): amber brackets and a bar "That code isn't a token. Show the token's QR code and try again." for 4 s; scanning goes on.
5. **Result cards** over the picture dimmed to a quarter (icon, title, one line, and where the panel restarts a bar and "The panel restarts in N s").

| Card | Title | Line | Shown |
|---|---|---|---|
| Checking | Checking with Home Assistant | The token is tried before it is saved. | until Home Assistant answers (the spinner stops after 5 s) |
| Saved | Token saved. Restarting. | Your layout, Wi-Fi and address are kept. | 3 s, then restart |
| Refused | Home Assistant refused this token. | Create a new long-lived token and scan it. | 8 s, then restart |
| No answer | No answer from Home Assistant. | The token wasn't saved. Check it's running, then try again. | 8 s, then restart |
| Not saved | Couldn't save the token. | The old one is still there. Try again. (or: The saved settings can't take it. Choose Set up again.) | 8 s, then restart |
| Timed out | No code read in 45 seconds. | Try again, or choose Set up again. | 6 s, then restart |
| No camera | The camera didn't start. | Restart is automatic. Try again, or choose Set up again. | 6 s, then restart |

**Rules.** Every way out restarts the panel, because the camera driver cannot be shut down and the touch controller is not usable afterwards; the start-up card comes back after the boot.
Only the token is replaced (Wi-Fi, address and layout stay), and only after Home Assistant accepted it. The token is never printed or logged, only its length.
The code on the computer should be as large as the screen allows and not behind glare. It reads codes with a logo in the middle, but not one that is cut off.
A "Too dark" hint was designed and dropped: the camera's exposure follows a dim screen (the brightest 5 % of the picture stayed at 150 to 250 in dim tests), so brightness is not what stops a read.

### Suggestion rules (what is pre-selected)

- Select: lights (groups and lamps), media players, fans, humidifiers, vacuums, door contact sensors,
  scenes (bundled per room), plugs.
- Do not select: `entity_category` diagnostic/config, unavailable devices, phone trackers,
  printers and other "Other", automation switches.
- Mark duplicates (same device name from several integrations) and keep only the first selected.

### On-screen keyboard

QWERTY plus number row, Shift, Delete, 123/abc toggle, `@ . -`, Space, Done. Keys flex to fill the
width. Shift is one-shot. Password fields mask input with a Show toggle. When the keyboard opens,
the screen content lifts so the focused field and its primary button remain visible.

## 3. Dashboard

Left rail (136 px): **Home**, **Rooms**, **Devices**, **Settings**. Top bar (88 px): clock over date,
weather, doors status, ambient-mode button, Edit.

### Information architecture

- **Home**: "Now" strip (lights, media, vacuum, air quality; each tappable), a grid of room cards
  with live glow and a power button, an "All lights off" button plus four favourite scenes.
- **Rooms**: list of rooms with live summaries → **Room detail** with sections Lights, Media,
  Climate & air, Cleaning, Doors & security, Scenes, and a master "All lights on/off".
- **Devices**: tabs by type (Lights, Media, Climate & air, Cleaning, Security, Scenes); inside a
  type, devices are grouped by room.
- **Settings**: connection health, brightness, dim timer, motion (Full or Reduced), Manage devices
  (re-runs provisioning), ambient preview, sign out.

Rooms and Devices are two routes to the same tiles and the same control sheet. "Whole home" holds
devices with no room.

### Tile

148 px tall, three per row on a content width of 1096 px (356 px each), 14 px gaps. Tapping the tile
toggles; the `⋯` button opens the control sheet. (On device, a long press on the tile can do the
same.)

| Element | Rule |
|---|---|
| Icon | 38 px, tinted with the device's own colour when on |
| Name | 26 px bold, single line, ellipsis (about 22 characters fit) |
| State | 22 px, always text ("On · 60%", "Docked · 100%") |
| Background | Off: Surface 2. On: gradient of the device colour at 10–38 % alpha (brightness) |
| Border | 2 px at 55 % of the device colour when on |
| Extras | Brightness bar for lights, equaliser for playing media, pulsing ring for cleaning, spinning icon for fans |

### Room card: two buttons in one (2026-12-23)

A room card has two tap zones, as in Google Home:

- **Left strip (100 px, a 72 px round button with the room's icon):** the quick switch. It moves the room's **lamps and plugs** and nothing
  else (not media, fans, doors or climate): if any of them is on, all go off; otherwise all go on. An offline device is skipped, and one
  already in the target state is not touched. The strip lights while pressed; the round button's outline takes the card's lit colour.
- **Rest of the card (name, "N of M on", the arrow):** opens the room, as before.
- A thin line separates the two, so the split can be seen before touching. A room with no lamp or plug has no strip and the whole card opens
  the room.
- Offline: "Not sent: no connection" (the same note a tile gives). If some commands could not be queued (16 at a time): "Some devices did not
  switch". If every lamp and plug in the room is offline: "Nothing to switch: they are offline".
- The card text is "4 of 10 on" when something is on, else "10 devices" (it was "4 on · 10 devices"; the strip leaves 264 px).
- Risk to know: a plug counts. A plug that feeds a router, a freezer or a NAS goes off with the room. Room-level choice of which devices
  the switch moves is not built.

### Settings sheet layout (2026-12-23)

Four tabs shown as symbols only, centred in the header: a screen (Display), network bars (Setup), an "i" in a circle (About), a grid (Devices). Each is 108 x 64 px.
Without text, the subtitle names the open tab: "Display · saved at once", "Setup · set up again, erase", "About · this panel", "Devices · show or hide". The panel has no screen reader.

**Devices tab (Manage devices).** Every device the layout knows, grouped by room, two columns of 80 px rows: name, its kind ("Light", "Media player", ...), the word
**Shown** or **Hidden** and a switch (a row anywhere is the touch target). The list scrolls; it is built when the tab is first opened. Nothing is saved at once: the
footer says "65 shown, 2 hidden. Save to apply." and a **Save and restart** button appears once something differs (the home screen is built at start-up, so the
panel restarts to show the change; about 4 s). The last shown device cannot be hidden ("Keep at least one device shown."). A hidden device keeps its room,
kind, name and place, so showing it again needs nothing from Home Assistant and puts it back where it was. A layout edited from a computer in the meantime refuses the
save ("The layout changed from a computer. Close Settings and open it again."). Adding a device Home Assistant offers but the layout never had still needs the setup page
(from a computer, or Set up again): the panel does not fetch the registries while it runs.

Grid used by all three tabs (pixels, sheet top at y 96):

| Rule | Value |
|---|---|
| Side margins | 32 left and right; the close button too (76 px round, right edge at 1247) |
| Header | tab strip and close button 76 px tall, 6 px below the sheet's top edge; the strip centred on the screen |
| Label to its control | 16 px (a 32 px bold dim label, then the control) |
| Control to the next label | 32 px |
| Gutter between two columns | 12 px, the same as the gap between buttons; rows fill the width to the pixel |
| Text inside a card or row | starts 28 px in; dividers start there too |
| Control heights | 80 (buttons, switch row), 64 (tabs), 48 (About rows) |
| Radii | buttons 16, cards and rows 20 |
| Bottom | 32 px of margin to the screen edge for anything that sits at the bottom (Set up again) |

Setup tab, bottom row (32 px above the bottom edge): **Erase everything** at the far left (coral text), and opposite it "Wi-Fi or Home Assistant changed?" with
**Set up again**. Each asks once, in the same row: Set up again with "Restart into setup? Your layout is kept." (Cancel, Restart); Erase everything with
"Erase everything? This can't be undone." and the line "Deletes Wi-Fi, token, devices and layout. Home Assistant is not changed." (Keep everything, Erase in
coral). A failed erase says "Could not erase everything. Try again." The destructive button is kept far from the everyday one.

About: two cards (this panel; its connections). In a row the name, value and detail share one baseline. The licence and the expanded name sit under the cards,
on the left margin. Seven taps on the Version row (no hint) play the start-up sequence ([07 §9a](07-provisioning.md)).

### Control sheet (bottom sheet, 480 px)

Dimmed scrim; tap outside or ✕ to close.

| Device | Controls |
|---|---|
| Light | Power, brightness slider, colour-temperature slider, 8 colour swatches (white-only lamps show white swatches only) |
| Fan / purifier | Speed: Off, 25, 50, 75, 100 %, Auto, Sleep; PM2.5 reading and verdict |
| Humidifier | Power, target humidity 30–80 %, mode (Auto, Normal, Sleep), room temperature and humidity |
| Vacuum | Start/Resume, Pause, Dock; suction (Quiet, Balanced, Turbo, Max); battery |
| Media | Previous, Play/Pause, Next, volume, now playing |
| Door sensor | Read-only status |

The capabilities (speeds, modes, ranges) come from entity attributes at runtime: for example the
purifier's `preset_modes`, the humidifier's `min_humidity`/`max_humidity` and `available_modes`, the
vacuum's `fan_speed_list`, the light's `supported_color_modes`.

### Edit mode

Edit button turns into Done. Room cards show earlier/later arrows; tiles wobble and show a ✕ badge
to hide them; a "+ Add or remove devices from Home Assistant" button re-opens the provisioning
device chooser. Hidden items go to the profile's `hidden` list.

### Alerts

A banner drops from the top for events like "Front door opened" (coral) or "Wi-Fi connection lost"
(amber), stays 7 s and dismisses on tap. Mint is for a notice with nothing to do: "Back online" follows
an outage alert, once. A banner that needs the owner ("Home Assistant refused the sign-in") stays 60 s,
not for ever (a banner holds the screen dimmer off), and a tap on it opens Settings on the Setup tab.
A door's name is cut to 24 characters so that "opened" is never the part that is lost. A persistent "Live" indicator on the rail shows connectivity;
when HA is unreachable, tiles dim and controls are paused rather than silently failing.

### Ambient mode

Full-screen dark clock with date, outside temperature and a lights summary. Tap anywhere to wake. On
device it also starts after the dim timer, at a reduced brightness.

## 4. Visual tokens

| Token | Value | Use |
|---|---|---|
| Ground | `#0D1017` | Background |
| Surface 1 / 2 / 3 | `#161A23` / `#1B202B` / `#2A3140` | Panels / tiles / buttons |
| Text / Dim | `#EEF1F6` / `#A3ACBD` | Primary / secondary (15.4:1 and 7.6:1 on Surface 1) |
| Amber | `#FFB02E` | Accent, lights, primary actions (text on it: `#1A1204`, 10.2:1) |
| Sky / Violet / Mint / Coral | `#5CC8F5` / `#B79CFF` / `#6FD39A` / `#FF8A66` | Climate / media / cleaning and success / alerts |

Type: Inter in two weights (500, 700), six sizes: 22 caption (the minimum), 26 label and body, 32 title,
40 headline, 56 display, 210 ambient clock. Rationale and font pipeline in [04-fonts.md](04-fonts.md). Radii: tiles 24,
cards 22–26, buttons 20, keys 14. Grid: 8 px base; screen padding 24.

Never colour alone: every state change also changes text and, for active devices, shows motion or a
bar. Coral and mint are never the only difference between two states.

## 5. Motion

Animate transform and opacity only. Keep at most three large animations running at once. Target
30 fps minimum; measure first (see [02-architecture.md](02-architecture.md), M0).

| Animation | Time | Notes |
|---|---|---|
| Tile state change | 350 ms | Cross-fade background, glow, border |
| Press | 120 ms | Scale to 0.97 |
| Light glow | 300 ms | Shadow width/opacity follow brightness and colour |
| Fan spin | 0.7–2.6 s per turn | Faster at higher speed; stops when off |
| Vacuum pulse | 1.6 s loop | Expanding ring while cleaning |
| Equaliser | 0.5–0.9 s | Three bars while playing |
| Sheet | 300 ms in, 220 ms out | Slide up with scrim fade |
| View change | 300 ms | Content rises 22 px while fading in |
| Alert banner | 350 ms | Drops from top |

**Reduced motion** (Settings, or an OS-level equivalent when one exists): keep the colour and text
changes, drop translation, rotation and pulses; spinners become a static ring with a label.

## 6. Accessibility and ergonomics

- Contrast: all text pairs listed above meet 4.5:1 on their surface. Text is never under 22 px (1.9 mm, 12 sp on this panel).
- Targets: primary ≥ 88 px (7.6 mm), floor 81 px (7 mm), at least 12 px between targets.
  **Known deviations in the mockups** to fix when building: keyboard keys 68 px tall, `⋯` and remove
  badges 64 px, provisioning Back/Continue 76 px and form buttons 72 px, room power buttons 76 px.
- Device control sheets (`gallery/sheets.cpp`) use a 72 px (6.2 mm) floor, below the 81 px target above, because the vacuum
  Control tab needs 8 suction chips plus 4 buttons in 392 px. The gallery audits this on the device (`[a11y]` lines);
  a switch row is one 80 px target, sliders have an 80 px hit area. Resting controls carry a 2 px outline `#6A7388`
  (3.4:1 on sheet and surface, WCAG 1.4.11); the selected tab is a light pill; pressed controls lighten.
- State is never colour-only (see tokens). Icons have text labels or accessible names.
- In the mockup, every control is a real button or input so keyboard and screen-reader testing works
  there. On the device there is no screen reader; the equivalent is large type, high contrast and
  no time-limited controls (alerts persist until dismissed, except informational banners).
- Not covered: testing with a finger on the real panel, glare on a wall mount, and viewing distance.
  Do that on the device before finalising sizes.

## 7. Mapping mockup → implementation

| Mockup | Firmware |
|---|---|
| `RAW` list in Provisioning | `ha/registry.*` joins and suggestion rules |
| Step state in Provisioning | `ui/provision/*` state machine; each step a screen |
| `INIT` devices in Dashboard | model fed by `subscribe_entities` |
| `tileOf()` | `ui/widgets/tile.*`: one widget, content chosen by `Kind` |
| Sheet markup | `ui/widgets/sheet.*` with a per-kind content builder |
| Settings state | `app/settings.*` (NVS) |

## 8. Copy to review

New or reworded operator-facing text in safety-relevant flows (sign-in errors, "Sign out", the
"Doors open" alert, "Wi-Fi connection lost") should go through UX-copy review before release.
