# Tab5 Home Assistant panel: design docs

Replaces the hard-coded dashboard in `src/ui.cpp` / `include/config.h` with a registry-driven
panel: the user connects to Home Assistant, picks what to show, and the UI is built from that
selection.

| Doc | What it covers |
|---|---|
| [01-research.md](01-research.md) | What was researched, what was verified against the live instance, what is still unverified |
| [02-architecture.md](02-architecture.md) | Protocols, data model, profile format, firmware modules, milestones |
| [03-ux-spec.md](03-ux-spec.md) | Provisioning flow, dashboard IA, components, states, motion, accessibility |
| [04-fonts.md](04-fonts.md) | Which fonts the Tab5 toolchain has, what is missing, recommended type scale and font pipeline |
| [05-implementation-map.md](05-implementation-map.md) | What exists in the repo, layer and component map, entity-to-UI-to-call table, measured baselines, milestone status |
| [06-performance.md](06-performance.md) | Every memory and speed optimization, why it was done, what it measured, what was tried and dropped, how to reproduce |
| [07-provisioning.md](07-provisioning.md) | Setup from a web page served by the panel (replaces the on-panel flow in 03): modes, the page, HTTP interface, storage, milestones |
| [08-device-groups.md](08-device-groups.md) | One device exposed as several entities (a TV as Cast, Android TV and DLNA players): measurements, grouping, roles, profile changes, tests. Design only |

## Interactive mockups

Claude artifact (private to the owner): <https://claude.ai/artifact/PCByhZ6mxxLTJ5en3mj6ZE>. A copy of its files is in
[../../mockups/ux-mockups/](../../mockups/ux-mockups/); [../../mockups/](../../mockups/) has copies of every mockup artifact for this project.

| Artboard | Try this |
|---|---|
| 1 · Provisioning | Get started → pick `HomeNet-5G`, type 8+ characters, Join → select the Home instance → sign in (all three tabs work) → scan → choose devices (rooms rail, Select all per type, show hidden items) → Finish → Open dashboard |
| 2 · Dashboard | Tap tiles; `⋯` opens a control sheet (light, fan, humidifier, vacuum, media); room power buttons; Rooms and Devices views; Edit (reorder, remove); Settings (brightness, reduced motion, simulate door alert, ambient clock) |
| 3 · Design spec | Data-flow, state machine, IA, tokens, touch-target maths, motion table |

Everything in the mockups is simulated (Wi-Fi scan, mDNS, sign-in), but entity names, rooms and
counts come from a real Home Assistant 2026.6.3 instance.

## Decisions that need your call

1. **UI toolkit.** Resolved at M0: LVGL 9.6 on Arduino, measured on the Tab5 (numbers in
   [05](05-implementation-map.md) §6). No move to ESP-IDF needed.
2. **Sign-in method.** Recommended: Home Assistant's own login flow on the device (username,
   password, MFA step), storing only the refresh token. Phone hand-off is a nicer-to-have. Pasting a
   long-lived token stays as the advanced option.
3. **Home Assistant version.** The instance is on 2026.6.3. The HA docs now reference 2026.12.x. A
   docs-site banner mentioned a "critical security update" but it could not be read in the fetched
   page, so it is **unverified**. Check the release notes before exposing HA beyond the LAN.
4. **Text size.** Resolved in the mockups (v0.2): minimum 22 px, six sizes, two weights, tiles 3 per
   row. v0.1 had 35% of dashboard text under 20 px, about 11 sp or less on this screen. Keep native
   1280×720; see [04-fonts.md](04-fonts.md). Confirm legibility on the real panel at M0.
5. **Tab5 hardware revision.** The Tab5 ships with two panel/touch combinations (ILI9881 + GT911,
   later ST7123). Confirm M5GFX autodetects yours before debugging "black screen" or "no touch".

## Status

Design plus an on-device prototype. `env:gallery` renders every font, icon, motion variant and ten
device control sheets, and measures them. `env:tab5` is still the old hard-coded dashboard; the
Home Assistant client (M1) and the profile and capability rules (M2) are the next work. See
[05-implementation-map.md](05-implementation-map.md).
