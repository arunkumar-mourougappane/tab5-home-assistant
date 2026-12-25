# 08 · One device, several entities

Status: **design only (2026-12-25).** Nothing is built. Nothing was run on the Tab5: the panel was in its 24 h soak, and the measurements
below were taken through Home Assistant's API from a computer.

## 1. The problem

Home Assistant often exposes one physical device as several entities from different integrations. A TV is the common case: the
same TV can appear as a Cast player, an Android TV Remote player and a DLNA player, plus a `remote` entity. Each does part of the job.

Today `suggest()` ([selection.cpp](../../lib/hacore/src/selection.cpp)) puts candidates of the same kind and name in one group, keeps one
(available, then most features, then one with a room, then the first) and starts the others hidden as `Hide::Duplicate`. "Most
features" is a poor test: on the TV measured below, two players tied on feature count and the one that can switch the TV on and off
was hidden. No single player covers everything, so keeping one loses something whichever it is.

## 2. What was measured

One Sony Google TV with three media players, driven through Home Assistant on 2026-12-25 (the TV was playing; every setting was
restored afterwards). Only these three integrations were measured. Everything else in this document that names an integration is a guess.

| | Cast | Android TV Remote | DLNA |
|---|---|---|---|
| State while the TV was on | followed the cast app: `off`, `paused`, `playing` at different times | `on` throughout; marked "assumed" | `idle` throughout |
| Power off / on | `turn_on`, `turn_off` listed; not tested | worked: `off` in 2 s, `on` in 1 s | no power |
| Volume read | live, within 1 s of any change | none (step only) | stale: did not follow changes made through the others |
| Volume set | worked, read back in 1 s | no slider | worked; Cast followed in 1 s |
| Mute | worked, read back in 1 s | none | did not follow Cast's mute |
| Play and pause | worked, 1 s each way | not tested | not tested |
| Now playing | app name only | app name only | none |
| When the TV was off | `off`, no volume | `off` | `unavailable` within 8 s |

None of the three had a source list or a title. Limits of the evidence: one TV; DLNA was watched for 8 to 10 s, so a slower poll
could still catch up; app launch, `send_command` and Cast `turn_on` were not tried.

## 3. Design

### 3.1 Grouping

Key: kind, name (case-insensitive) and room. Two guards stop unrelated things from merging:

- both must have the same device class when both report one (a `tv` and a `speaker` with one name stay apart);
- an entity with no room joins a group only when exactly one room group has that name.

Entities of one platform are never merged with each other (as today). Names and rooms are the only key: MAC, IP and hostname are not
reliable here (the three devices had different MACs, Cast has none, and Home Assistant exposes no hostname for two of them), and the
panel cannot see DHCP or router data in any case.

The grouping applies to every kind. Kinds without a role plan (section 3.2) keep today's behaviour: one is kept, the rest are hidden.

### 3.2 Roles

A role plan says which member answers which question. Media players have these roles:

| Role | Needs | Used for |
|---|---|---|
| Power | `TURN_ON` and `TURN_OFF` | the on and off button; whether the group is "on" |
| Volume | `VOLUME_SET`, else `VOLUME_STEP` | slider or +/- buttons; the level shown |
| Mute | `VOLUME_MUTE` | mute button and state; follows Volume |
| Transport | `PLAY` or `PAUSE`, track features, `SEEK` | play and pause, previous, next |
| Now playing | any of app, title, artist | the sub-title and title |
| Source | `SELECT_SOURCE` and a source list | the source list |

### 3.3 Choosing a member for a role

For each role, among the members that have the capability, in order:

1. a platform hint (a small table of platform names with a rank per role; an unknown platform ranks neutral, so the rule falls back to
   capabilities alone);
2. Power only: device class `tv`;
3. Transport and Now playing only: the member whose state is `playing`, `paused` or `buffering` now;
4. the member with the most features;
5. the first in the profile.

Starting table, to be extended as hardware is tried: Power prefers integrations that talk to the TV itself (Android TV Remote, Bravia
and similar) over generic renderers (Cast, DLNA, UPnP). Volume, Mute, Transport and Now playing prefer Cast over DLNA. Only Cast, DLNA
and Android TV Remote were measured.

The person can override any role in setup (section 3.7); an override wins over the rules.

### 3.4 One view from several members

The merged `MediaView` takes each field from its role's member:

- `on` comes from the Power member (the primary when none). That makes the group read "on" while Cast says `idle`.
- `available` is true when any member is available. When every member is unavailable the tile says "Player unavailable", as now.
- when the group is off, volume, mute, title and transport are not shown (as `media_view` already does for one player).
- volume is a slider when any member has `VOLUME_SET`, +/- buttons when only `VOLUME_STEP` exists.

### 3.5 Commands

Each `MediaCall` goes to the entity of its role: power to the Power member, volume and mute to the Volume member, play and pause to the
Transport member. The pending-edit bookkeeping (a setting sent, an echo awaited, a verdict when none comes) watches the member that
will echo, which is the one that was sent to.

### 3.6 Fallbacks

- If the Power member is unavailable, the next member with power takes the role. If none has power, the tile has no power button.
- If a role has no member, its control is absent, as it is today for a player without that capability.
- Roles are recomputed when a member's availability changes, so a member that returns takes its role back.

### 3.7 Profile, setup and subscriptions

- **Profile.** A `ProfileEntity` gets an optional `members` list (ids, with an optional role override each). The tile is the primary entity; the
  others are not tiles. Open decision: write profile version 2 only when a group exists, so an older firmware reports `TooNew` and leaves
  the file alone. Without that, an older firmware drops `members` the next time it saves (it keeps unknown fields at the top level only).
- **Setup page.** The device list shows one row per group. `suggest()` returns the members with the candidate, and `left_out` counts
  merged members as their own reason. New wording for the row and for the override goes through the UX-copy review, and the override
  gets an accessibility check by calculation, as for other new UI.
- **Subscriptions.** `HaClient::begin()` is given the ids of the profile's entities only
  ([home_main.cpp](../../live/home_main.cpp) near the id list). A member's id must be added to that list, or its state never arrives.
- **Manage devices** is unchanged: it shows and hides the tile, and the members go with it.

### 3.8 Where the code goes

| File | Change |
|---|---|
| `lib/hacore/src/group.h`, `group.cpp` (new) | grouping and role plan; pure C++, host-tested |
| `lib/hacore/src/selection.cpp` | use the grouping; candidates carry members |
| `lib/hacore/src/profile.cpp`, `profile.h` | `members` in `ProfileEntity`; version decision above |
| `lib/hacore/src/capabilities.*` | keep `device_class` as a string (the attribute is already read; only `door` is derived today) |
| `lib/hacore/src/media_view.cpp` | merge the members' views |
| `live/home_main.cpp` | route commands, subscribe to members, recompute roles |
| `assets/web/setup.html`, `lib/hows` | the group row and the role override |

The sheet code in `gallery/` should not change: it talks to `MediaHooks`, and the hooks do the routing.

## 4. Order of work

1. **Small interim fix.** Change the tie-break in `better()` to prefer device class `tv`, then power, then volume, so the Android TV
   player is the one kept. It needs `device_class` in `Capabilities`. Power and the on state become right; the slider and now-playing
   are lost, as today.
2. **Group and role plan** in `hacore`, with host tests (section 5).
3. **Profile, setup page, subscriptions and routing.**
4. **Check on the panel after the soak**, then record the result here.

## 5. Tests

Host (`pio test -e native`), planned and not written:

- fixtures with the measured shape: three media players with the capabilities in section 2, plus a `remote`;
- the plan picks Android TV Remote for Power, Cast for Volume, Mute, Transport and Now playing, and leaves DLNA unused;
- a `tv` and a `speaker` with the same name and room are not merged; two TVs of one name in different rooms are not merged;
- an entity with no room joins a unique group, and stays out when two room groups share the name;
- Power member `off`: the merged view is off with no volume or title; Cast `idle` alone does not turn the tile on;
- Power member unavailable: the next member with power takes the role, and returns it when back;
- a group with no member that can set volume gets +/- buttons; one with none gets neither;
- the profile round-trips `members` and an override; an old profile without them loads unchanged;
- a command lands on the entity of its role.

On the panel (not run): the media sheet of a merged TV opens, shows the right on and off state, sets the volume, mutes, pauses, and
switches the TV off and on; the panel subscribes to the members (the state store holds them); heap and render time are unchanged.

## 6. Open questions

- Why DLNA's volume read goes stale (a slow poll, or no event subscription) is not known.
- The platform table is a first guess outside the three measured integrations.
- If the Bravia integration is added to Home Assistant, it should rank first for Power, Volume and Source; it has not been tried here.
- Cast's state flips between `off`, `idle`, `paused` and `playing` around power changes. A debounce on the merged `on` may be needed once
  it is seen on the panel.
- The `remote` entity (key presses, app launch) is not a media role. It is left for a later change.
- Other kinds (a light and a switch for one fitting, a fan and its humidifier) could use the same grouping with their own roles.
