# 06 Performance: what was optimised, and why

Every change made for speed or memory in the live app (`env:live` and the environments that extend it), what it was for, what it
measured, and what was tried and dropped. The numbers come from the device (M5Stack Tab5, ESP32-P4), not from estimates; where a
reason is inferred rather than traced, the text says so. Build flags are in `platformio.ini` under `[env:live]`.

## 1. What is being optimised

Two things limit this app, and they are different:

- **Internal RAM** (about 500 KB at boot). Wi-Fi, the HA client, the web socket, and every small allocation compete for it. When
  it ran short the Home Assistant TCP connects timed out (section 3, item 2).
- **Time to redraw.** The 1280 x 720 panel is a single RGB565 frame buffer in PSRAM that is scanned out continuously. LVGL renders
  the changed area in horizontal strips; each strip has to be rendered, then rotated (the UI is landscape, the panel is portrait)
  and copied into the frame buffer.

PSRAM is 32 MB and almost unused (about 2.2 MB, of which 1.8 MB is the frame buffer), so most of the memory work is about moving
things out of internal RAM, and most of the speed work is about the flush path.

## 2. How it is measured

`env:live_perf` builds the home screen app with a benchmark (`perf()` in `live/home_main.cpp`) that runs after Home Assistant is
live and sends nothing. The layout is chosen with `PERF_FLAGS`:

```
PERF_FLAGS="-DSTRIP_ROWS=36 -DLVGL_PSRAM -DJSON_PSRAM -DNEW_PSRAM -DTASK_PSRAM -DFAST_FLUSH -DFLUSH_TASK -DFAST_PPA" pio run -e live_perf -t upload
```

It forces ten full-screen redraws (`lv_obj_invalidate` plus `lv_refr_now`) of five screens (home, the biggest room with 16 tiles,
the lamp sheet over it, the thermostat sheet, the clock) and prints, per screen, the average and maximum time of a refresh and how
much of it was flush and how much render. It also prints what LVGL drew while a room, a sheet and the clock opened (the
animation lines: 1 to 5 ms per frame, with one full-screen frame at the start). `-DLVGL_PROFILE` adds a per-function breakdown
(section 6). A forced full redraw is the worst case: in use most redraws are small (a slider, a label, an icon).

All runs used the same board, the same profile (7 rooms, 67 entities) and the home screen as the start screen
(`-DPANEL_START="home"` in `env:live_perf`; the saved profile can start on the clock, which would put the clock overlay over
every measurement).

## 3. Memory: what was done

| # | Change | Why | Result |
|---|---|---|---|
| 1 | Tiles are built only for the open room, at most 24 per room (`kMaxTiles` in `gallery/home.cpp`) | An LVGL object costs about 350 B of internal RAM and a tile is about 7 objects. Building all 67 tiles at start would take about 165 KB (2.5 KB each, from the comment in `home.cpp`) | Heap is flat when rooms are opened and closed three times over; a room of more than 24 tiles shows the first 24 and logs it (the biggest has 16) |
| 2 | Draw strips of 36 rows, down from 72 | Two strips of 72 rows are 2 x 180 KB of internal RAM. With them the app had 82 KB free at boot and the Home Assistant TCP connects timed out (3 s, repeatedly) in two runs of three | With 36 rows (2 x 90 KB): 193 KB free and connected every time. The cause was inferred from that change, not traced |
| 3 | `-DLVGL_PSRAM`: all LVGL allocations in PSRAM (`gallery/lv_alloc.cpp`) | ESP-IDF's `malloc` here sends anything of 4 KB or less to internal RAM first (`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096`), so every LVGL object and style took internal RAM although PSRAM was almost empty. The custom allocator uses `heap_caps_malloc` on PSRAM and falls back to internal RAM when it is full | About 60 KB more internal RAM free at the same strip size; costs 1 to 3 % frame time (the objects now live behind the PSRAM cache) |
| 4 | Pre-rendered gradient strips for the sliders (`ui_strip`, `ui_strip_fill`) | A hue, saturation or colour-temperature track is a gradient that is the same until the hue changes. It is drawn once into a buffer and shown as an image, and only refilled when the hue moves, instead of being computed with every redraw | Earlier work; not re-measured here |
| 5 | Icons as 111 A8 (alpha only) images, one colour chosen at draw time; fonts as 4 bpp bitmaps with a limited glyph set, uncompressed | One bitmap per icon serves every colour and state; the glyph subset keeps the fonts small (see `04-fonts.md`) | Earlier work; sizes in `04-fonts.md` |
| 6 | The offline veil is a childless box at opacity 60 (24 %) | LVGL allocates an offscreen layer for a container with children at opacity under 255. A box with no children does not | No layer; the text under the veil stays readable (4.7:1 for dim text) |
| 7 | `-DJSON_PSRAM`: the state store's documents and the documents the message parser reads into are in PSRAM (`lib/hacore/src/json_alloc.h`, `PsDoc`) | Each entity keeps its attributes in a small JSON document (about 0.4 KB, 67 of them) and every message from Home Assistant is parsed into a filter and a document; each piece is below the 4 KB limit, so all of it was in internal RAM. Nothing reads them in a render loop | Internal RAM free 151 to 187 KB, low point 117 to 166 KB; frame time unchanged (section 5.1) |
| 8 | `-DNEW_PSRAM`: C++ `new` and `delete` in PSRAM (`gallery/new_alloc.cpp`) | The app's `std::string`, `std::vector`, `std::map` and `std::function` objects (entity ids, the state map, the tile lists, the callbacks) allocate through `operator new`, in pieces far below 4 KB. C code (Wi-Fi, lwIP, FreeRTOS) uses `malloc` and is not touched | 187 to 235 KB free, low point 166 to 215 KB; about 0.3 ms (1 %) of frame time |
| 9 | `-DTASK_PSRAM`: the Home Assistant task's 16 KB stack in PSRAM (`lib/hows/src/ha_client.cpp`, `xTaskCreatePinnedToCoreWithCaps`) | The task only polls a socket and parses JSON, and a stack is an internal-RAM block that nothing else can use | 16 KB; at most 0.2 to 0.8 ms (0.5 to 1.5 %) of frame time, close to the run-to-run noise (about 0.3 ms) |

Rejected, memory:

| Change | What happened | Why not |
|---|---|---|
| 24-row strips as the default (tried, then reverted) | Internal RAM low during a Wi-Fi drop went from 30-32 KB to 84 KB | Full redraws are about 13 % slower (144 to 163 ms home, 166 to 187 ms room): a 1280 x 24 strip needs 30 flush calls instead of 20. Once item 3 freed memory the larger strip was affordable again |
| The flush task's 4 KB stack in PSRAM | Frame time up 0.5 to 1.8 ms (2 to 3 %: home 34.4 to 34.9, clock 56.9 to 58.0) | The flush task runs for every strip, so its stack is hot, and 4 KB is not worth 2 to 3 % |
| Draw strips in PSRAM (`-DDRAW_BUF_PSRAM`, 24, 36 or 72 rows) | Internal RAM 331 KB free with a room open, low 293 KB | 2 to 21 % slower than internal 24-row strips depending on size (section 5): the renderer writes into PSRAM. Not needed once item 3 gave 118 KB or more at the low point |
| Draw strips in PSRAM again, with the PPA in use (`-DDRAW_BUF_PSRAM`, 36, 72 and 144 rows, the other memory changes on) | Full redraw home / room / lamp / thermostat / clock, ms: 36 rows 97.9 / 115.7 / 119.8 / 98.0 / 133.4; 72 rows 93.6 / 116.2 / 114.8 / 93.9 / 139.7; 144 rows 89.8 / 117.2 / 109.0 / 89.9 / 133.3, against 34.6 / 51.3 / 53.4 / 34.4 / 56.6 with internal 36-row strips. Internal RAM free at the end 429 KB (low 395) against 250 KB (low 221) | The flush goes from 19 ms to 71 to 85 ms: the PPA reads its source through the PSRAM cache and the strip has to be written back first, and a bigger strip only brings it down slowly. 2 to 4 times slower for 180 KB, and the render itself is slower too (up to 59 ms against 37 ms for the clock). The start-up check against M5GFX passes with a PSRAM strip (0 of 3840 rows differ), so it is correct, only slow |
| Internal strips of 72 rows, with the other memory changes on | The second 180 KB block could not be allocated; the board stops at `FATAL: draw buffer allocation failed` | Does not fit, even though 250 KB are free at 36 rows: the two blocks have to be contiguous, and the largest free block after the first is too small |

## 4. Speed: what was done, in the order it was done

Full-screen redraw time in ms, home / room / lamp sheet / thermostat sheet / clock.

| Step | home | room | lamp | thermostat | clock |
|---|---|---|---|---|---|
| Start (M5GFX `pushImage` on the render core) | 145 | 166 | 164 | 183 | 174 |
| 1. `FLUSH_TASK` | 100 | 114 | 115 | 119 | 117 |
| 2. `FAST_FLUSH` (CPU copy, one write-back per refresh) plus `FLUSH_TASK` | 87 | 103 | 104 | 87 | 113 |
| 3. `FAST_PPA` (the default) | 34 | 49 | 52 | 34 | 55 |

### 4.1 Flush on the other core (`-DFLUSH_TASK`)

*Why.* `flush_cb` pushed the strip to the panel and returned only when it was done, so LVGL could not start the next strip
until then: total time was render plus flush (145 = 55 + 90 for the home screen). LVGL already had two strips, so the pipeline
was there and unused.
*What.* `flush_cb` queues the strip and returns; a task pinned to core 0 (`lv_flush`; the Arduino loop that renders runs on core 1)
does the push and calls `lv_display_flush_ready`. Only that task touches the display's pixels after start-up (brightness is PWM
and does not).
*Result.* 100 / 114 / 115 / 119 / 117: flush-bound at about 98 ms, rendering hidden behind it.

### 4.2 Direct copy into the frame buffer (`-DFAST_FLUSH`, `gallery/fast_flush.cpp`)

*Why.* M5GFX's `pushImage` rotates one pixel at a time through a function pointer (the panel is portrait, the UI is landscape),
about 28 MB/s. The panel's frame buffer is reachable (`Panel_DSI::config_detail().buffer`), so the copy can be done directly.
*What.* A landscape pixel (x, y) is at frame buffer row x, column 719 - y. For each source column the code writes the strip's
rows as one contiguous run in a frame buffer row, two rows per 32-bit store.
*First version was slower than M5GFX* (190 ms for home). It wrote the cache back per frame buffer row (1280 calls per strip): 82 ms
of write-back plus 53 ms of copy per frame. Fix: write the cache back once per refresh, after the last strip, as one range
(0.6 ms), since the DPI scan-out reads PSRAM and needs the data written back but not before the refresh is done.
*Result.* Copy about 54 ms (67 ms while the renderer runs; they share PSRAM bandwidth) and 87 / 103 / 104 / 87 / 113 with
`FLUSH_TASK`.
*Why it was still slow.* 1.8 MB is written in runs of 72 bytes into 128-byte cache lines, so each run costs partial-line
fills; inferred from the timing, not traced.
*Safety.* At start the code draws three random strips with M5GFX and with itself and compares all 3 x 1280 frame buffer rows read
back from memory; it falls back to `pushImage` if anything differs or the frame buffer pointer is missing.

### 4.3 PPA rotate and copy (`-DFAST_PPA`)

*Why.* The CPU copy was the remaining 54 to 67 ms of the flush. The ESP32-P4's pixel processing accelerator (PPA, scale-rotate-
mirror) can do the rotation by DMA, so the CPU is idle during it.
*What.* The strip is the input picture; the output block is a window of the whole frame buffer (a w x h landscape strip becomes
h columns and w rows at column 719 - y2, row x1). Landscape to portrait is a clockwise quarter turn, which the driver spells as
270 degrees counter-clockwise. Blocking mode, called from the flush task, so the task sleeps while the DMA runs.
*Result.* Flush 19 ms per frame instead of 67 and 34 / 49 / 52 / 34 / 55. The same start-up comparison against M5GFX runs for
this path first (0 of 3840 rows differ) and falls back to the CPU copy if the PPA is missing or differs. The speed and the picture
were confirmed on the panel by eye.
*Side effect.* Rendering also got faster (home screen 55 ms to about 31 ms when nothing overlaps). Cause, tested: the CPU
touching the frame buffer slows the renderer, because it displaces LVGL's data from the cache. Every CPU-copy variant rendered at
about 55 ms (M5GFX `pushImage` 55.7, direct copy with per-row write-back 54.7, with one write-back 56.5) and only the DMA path
at 31. To separate the explanations, the PPA path was run with the CPU reading the memory a CPU copy would have touched
(about 330 KB per strip: 72-byte runs in each of 1280 frame buffer rows) after every strip, and again reading and writing it
back unchanged. Render time, ms, home / room / lamp / thermostat / clock: PPA alone 30.9 / 49.1 / 48.3 / 31.0 / 56.8; plus the
read 55.3 / 76.9 / 73.8 / 55.3 / 85.8; plus read and write-back 60.4 / 82.4 / 79.5 / 60.4 / 93.4. A read leaves no dirty lines,
so the slowdown is mostly the loss of cached data (the renderer refetches LVGL's objects, styles and font data from PSRAM and
flash), with dirty lines adding a few ms on top. Which cache it is (the small L1 or the larger L2) was not separated. The
experiment is not in the code (it was a flag in `ppa_blit`'s caller that read or rewrote `d[k]` after each strip).
Consequence: keep the CPU away from the frame buffer and from big sequential reads between strips; anything that streams
hundreds of KB through the cache during a refresh costs the renderer about as much as the CPU copy did.

Rejected, speed:

| Change | Result | Why not |
|---|---|---|
| `-O2`, `-O3` for LVGL (it is built with `-Os`) | home 145.6 against 145.2 ms, clock 171 against 174 ms | No effect on render time; not worth the code size |
| LVGL's two software draw units across both cores (`LV_USE_OS` FreeRTOS, `LV_DRAW_SW_DRAW_UNIT_CNT 2`) | 55 / 80 / 74 / 55 / 89 ms against 34 / 49 / 52 / 34 / 54, and 14 KB less internal RAM | Slower; the cause was not looked into (shared PSRAM and task hand-off are candidates) |
| Strips in PSRAM | see section 3, retested with the PPA | 2 to 4 times slower |
| Cache the clock's time label as an image (`-DCLOCK_CACHE`) | clock 57.4 to 52.7 (RGB565) or 49.7 ms (A8) | Gain too small to matter; see section 6.1 |

## 5. Memory layouts compared (before the flush work)

Strip rows 36 unless stated; biggest room (16 entities) open.

| Layout | Internal free | Lowest | home / room / lamp / thermostat / clock (ms) |
|---|---|---|---|
| strips internal 36, LVGL internal (the old default) | 96 KB | 64 KB, largest block 30 KB | 144 / 166 / 164 / 181 / 173 |
| internal 24, LVGL internal | 156 KB | 122 KB | 163 / 187 / 183 / 209 / 201 |
| internal 24, LVGL in PSRAM | 214 KB | 176 KB | 166 / 191 / 185 / 213 / 209 |
| **internal 36, LVGL in PSRAM (kept)** | **151 KB** | **118 KB, largest block 75 KB** | **145 / 166 / 164 / 183 / 174** |
| strips in PSRAM 24, LVGL in PSRAM | 332 KB | 295 KB | 202 / 227 / 221 / 250 / 245 |
| strips in PSRAM 36, LVGL in PSRAM | 331 KB | 293 KB | 183 / 206 / 206 / 227 / 225 |
| strips in PSRAM 72, LVGL in PSRAM | 331 KB | 293 KB | 170 / 195 / 193 / 217 / 224 |

The default's full self-test (six sheet kinds, the clock, settings, a lamp edit and a media edit that HA does and does not show,
a 10 s Wi-Fi drop) had a heap low of 110 KB and was live again 1.8 s after Wi-Fi returned. That was before items 7 to 9 of section 3;
the same self-test with them has a heap low of 225 KB and is live again 1.8 s after Wi-Fi returns.

### 5.1 Moving small allocations out of internal RAM

Where the internal RAM went, before items 7 to 9 (the `[live] heap` lines of the self-test build, KB free):

| Point | Free | What happened |
|---|---|---|
| boot | 505 | |
| profile ready | 441 | Wi-Fi (ESP-Hosted) and the profile store: 64 KB |
| home shown | 206 | LVGL, the two 90 KB strips, the flush and Home Assistant tasks, the tile lists: 235 KB |
| self-test start | 151, low 117 | the Home Assistant client and the state store: 55 KB, and a 34 KB dip while it connects |

Each step added, same strips and flags, self-test build (KB free / low point), and the benchmark (ms, full redraw: home / room / lamp / thermostat / clock):

| Build | Self-test start | Low | home / room / lamp / thermostat / clock |
|---|---|---|---|
| default before | 151 | 117 | 34.2 / 50.8 / 52.2 / 34.1 / 56.2 |
| + `JSON_PSRAM` | 187 | 166 | 34.1 / 50.6 / 51.9 / 34.0 / 56.8 |
| + `NEW_PSRAM` | 235 | 215 | 34.4 / 51.0 / 52.6 / 34.4 / 56.9 |
| + both task stacks in PSRAM (rejected) | 254 | 233 | 34.9 / 52.0 / 53.3 / 34.6 / 58.0 |
| **+ `TASK_PSRAM`, Home Assistant task only (default)** | **250** | **225** | **34.6 / 51.3 / 53.4 / 34.4 / 56.6** |

The benchmark's heap line at the end: 149 KB free (low 115) before, 250 KB (low 221) after. PSRAM free goes from 30698 to 30596 KB
(about 100 KB). The self-test passes with all three (rooms, six sheet kinds, a lamp and a media edit with and without HA echoing it,
the clock, settings, a 10 s Wi-Fi drop that recovers in 1.8 s).

## 6. Where the render time goes now

`-DLVGL_PROFILE` (`include/lv_prof.h`, `gallery/prof.cpp`) times every LVGL function that carries a profiler macro, with its own
and its inclusive time, and the perf run prints the biggest after each screen. The hooks add time (the home screen takes 59 ms
profiled against 34 ms without), so these figures show where the time goes, not the real total. Per frame, the profiled build,
self time:

| Screen | blend (`lv_draw_sw_blend`) | task execution (`execute_drawing`) | glyphs (`..._draw_letter_internal`) | calls to blend | glyph calls |
|---|---|---|---|---|---|
| home | 11.0 ms | 7.3 ms | 4.4 ms | 1391 | 274 |
| room | 18.2 ms | 17.9 ms | 4.1 ms | 2710 | 268 |
| lamp sheet | 24.0 ms | 12.0 ms | 4.1 ms | 1730 | 251 |
| thermostat sheet | 11.0 ms | 7.3 ms | 4.5 ms | 1391 | 274 |
| clock | 16.5 ms | 8.0 ms | **18.5 ms** | 1549 | 457 |

Reading it:
- **Lamp sheet:** the largest part is pixel blending (24 ms): the gradient tracks, rounded buttons and their shadows, one blend
  call per area.
- **Clock:** the largest part is drawing glyphs (18.5 ms for 457 calls, 40 us each: the big digits are large A8 masks blended
  over the background).
- **Not a bottleneck:** the flush (19 ms, in the other task), waiting for it (`wait_for_flushing`, 1.4 ms) and style/layout work.

What that suggests, not done: the clock only changes once a minute, so its real cost is the redraw of the digits that changed,
not the full redraw measured here; which lamp-sheet widgets cause its 1730 blend calls was not traced. Neither would be seen
on the panel today (a full redraw is 34 to 55 ms, about three frames at 60 Hz), so they are listed here, not scheduled.
Caching the clock's digits was tried (section 6.1).

### 6.1 Clock digit cache, tried

`-DCLOCK_CACHE=1|2` (`gallery/clock.cpp`, off by default) draws the big time label once per minute into an image with
`lv_snapshot_take` (variant 1: opaque RGB565 on the clock's black; variant 2: an A8 mask recoloured to the text colour) and
makes the label draw nothing. Full-screen clock redraws, ms, same build as the default plus the flag:

| Variant | Clock refresh | Render | Cache size (PSRAM) | Against no cache |
|---|---|---|---|---|
| none (default) | 57.4 | 37.6 | 0 | |
| RGB565 | 52.7 | 32.5 | 314 KB | 4.7 ms, 8 % |
| A8 | 49.7 | 30.0 | 157 KB | 7.7 ms, 13 % |

Home (34.1 / 34.3 / 34.3) was untouched, and the internal heap was unchanged (low 116 KB against 110 KB, within run noise).
It helps less than the 18.5 ms glyph figure suggests: the cached image is still a 686 x 235 blend every frame, and the profiled
glyph time includes the profiler's own overhead (home goes from 34 to 59 ms with the hooks). Not profiled with the cache on,
so how much of the remaining 30 ms is the image blit is not known. Not checked on the panel: the drift that moves the clock
against burn-in (the image is a child of the same group as the label, so it should move with it), and the invalid-time case.

Verdict: not enabled. 8 ms off a frame nobody sees, once a minute, for 157 KB of PSRAM and a second code path. It stays in the
tree behind the flag so the numbers can be reproduced.

### 6.2 Tile motion

Media playing (three bars), a fan that is on (the icon turns) and a vacuum cleaning (a ring grows from the icon) move on their tiles in the
room modal ([03-ux-spec.md](03-ux-spec.md) section 5). Measured with `-DMOTION_DEMO` (a debug build that forces every tile of the busiest room, 16 tiles,
into some motion; it is not those devices' real state), six seconds each, internal heap 240 KB throughout:

| | busy time of the drawing core | note |
|---|---|---|
| LVGL animations (`lv_anim`), 16 tiles moving | about 71% (451 refreshes at 9.5 ms in 6 s) | LVGL's animation timer follows the display's 10 ms refresh period, so the tiles were redrawn at up to 100 fps |
| one 30 fps timer drives all of it (now) | about 45% (428 at 6.3 ms in 6 s) | the spec asks for 30 fps; this is what is built |
| reduced motion, 16 tiles | under 1% | the still poses; nothing runs |
| clock screen over the room | under 1% | the timer notices the clock and stops moving things |

A room card with a playing speaker, home screen shown (`-DMOTION_LIVE -DMOTION_HOME`, real state): 217 ms busy in 5 s (4.3%); 12 ms (0.2%) with Reduced.
Five card marks moving (`-DCARD_DEMO`, forced states: three rings and two sets of bars): 554 ms busy in 3 s (18%); 22 ms (0.7%) with Reduced.
Seven card marks moving (forced states: two rings, three turning fans, two sets of bars): 868 ms busy in 3 s (29%); 22 ms (0.7%) with Reduced.

The busy time is the refresh count times the average refresh time; the count includes empty refreshes that LVGL makes at 100 a second, so the
average alone understates it. 16 moving tiles is the worst case, not a normal room: with three tiles moving the cost should be about a tenth of a core (scaled from the 16-tile figure, not measured).
Not measured: the frame rate under a finger while tiles move, and a run longer than a few minutes.

## 7. Not measured

- The frame rate in use (a finger on a slider, a scrolling list) as opposed to forced full redraws.
- Whether the LVGL data being behind PSRAM costs more under longer sessions than in these runs of about 100 s.
- `HaClient::stop()` with the PSRAM stack (it parks the task, then `vTaskDeleteWithCaps`): the app never stops the client, so that path has not run on the device.
- A profile save (a flash write, with the cache off) while the Home Assistant task and the state store sit in PSRAM: the self-test and the settings sheet ran, but the write was not isolated.
- The cause of the two-draw-unit slowdown, and whether the rendering slowdown from CPU traffic is the L1 or the L2 cache (section 4.3 shows it is cache loss, not write-back).

## 8. Reproduce

```
# the layout in use
pio run -e live_home -t upload
# one layout of the benchmark
PERF_FLAGS="-DSTRIP_ROWS=36 -DLVGL_PSRAM -DJSON_PSRAM -DNEW_PSRAM -DTASK_PSRAM -DFAST_FLUSH -DFLUSH_TASK -DFAST_PPA" pio run -e live_perf -t upload
# the same with the per-function profile
PERF_FLAGS="-DSTRIP_ROWS=36 -DLVGL_PSRAM -DJSON_PSRAM -DNEW_PSRAM -DTASK_PSRAM -DFAST_FLUSH -DFLUSH_TASK -DFAST_PPA -DLVGL_PROFILE" pio run -e live_perf -t upload
```

Read the `[perf]` and `[prof]` lines on the serial port (115200). `PERF_FLAGS` must be set (it may be empty); the flags that are
not in it are off. The Home Assistant connection has to come up for the run to start, so a board whose network is stuck prints
no `[perf]` lines at all (a power cycle fixed that once).

## 9. Serial logging (measured 2026-12-24)

The firmware logs through `LOGI/LOGW/LOGE(tag, ...)` in `include/applog.h`, a thin layer over `Serial.write`. It adds the uptime and a level
(`[    12.345][I][live] storage mounted=1`), formats the line once and sends it in one write. `ESP_LOGx`, `log_x` and `printf` were measured and
rejected. The Tab5 build's `Serial` is the USB-Serial-JTAG port (`HWCDC`), and those three paths send each character on its own, with a USB flush per character.

Cost of one 55-character line, in the calling task (a throwaway benchmark on the panel, 100 to 400 lines per method):

| Path | Per line |
|---|---|
| format only (`snprintf`) | 12 us |
| `Serial.printf` / the `LOGx` macros | 34 us (worst 49 us with a second task logging, no lines lost or mixed) |
| `printf`, `esp_rom_printf` | 2.0 to 2.1 ms |
| `ESP_LOGI`, `log_i` | 7.2 to 8.0 ms |

The last two are CPU-bound and do not depend on the host. One `ESP_LOGI` on the UI task would take half of a 16 ms frame. Lines from IDF components
(`E (53719) ISP_CCM`) use the slow path too and are not routed through the macros.

Blocking, `Serial.write` with the default 256-byte ring:

| Situation | Timeout 100 ms (the core's default) | Timeout 0 |
|---|---|---|
| USB attached, port not open | one stall of 2.0 s (20 waits of 100 ms), as the source predicts | no wait; the line is lost |
| Host reading, one line at a time | fine | fine |
| Host reading, 100 lines of 60 bytes in a burst | none lost | 6 lost |
| Host reading, 30 lines of 200 bytes in a burst | none lost | 20 lost |
| Host open but not reading, 1 MB in 1 KB writes | up to 2.0 s per write | every write dropped |

With a 4096-byte ring the same bursts lose 1 and 6 lines at timeout 0, and none at 20 ms or 100 ms. With the host stopped, a 4 KB ring and a 20 ms
timeout still stall a write that finds the ring full by 0.4 s (51 times in 20 s), so a small non-zero timeout only moves the cost.

What the firmware does (`applog::begin()`): a 4096-byte ring, set before `Serial.begin`, and a timeout of 0, so no task ever waits on the port. The price
is that a burst larger than the ring is cut, and a write larger than the free space is dropped whole: the binary dumps (`screen_dump.h`, the camera
test) keep their own timeout and use `Serial.write` directly.

Not measured: the frame rate of the scan screen with logging on, bursts of IDF-component logs, and a panel with no USB host attached at all. The first row of
the stopped-host bulk run (256-byte ring, timeout 100) accepted all 1024 writes, which contradicts the earlier stopped-host run; it is not relied on.

### 9.1 Before and after the move to `LOGx` (2026-12-24)

`env:live_perf` with the shipping layout (`PERF_FLAGS` of section 2 plus `-DSTORE_PREFIX=\"p.\"` to use the panel's saved setup), the same board and
profile, three runs of each. Before is commit `12a2344` (plain `Serial.printf`); after is the `LOGx` migration plus the LVGL log routing.

| Screen (forced full redraw) | Refresh before, ms | Refresh after, ms |
|---|---|---|
| home | 49.4 | 49.0 |
| room, 16 tiles | 52.8 | 52.4 |
| lamp sheet | 54.1 | 54.0 |
| thermostat sheet | 76.6 | 76.4 |
| clock | 73.3 | 72.5 |
| room / sheet open animation, per frame | 2.5 / 1.7 | 2.3 / 1.5 |

Render and flush times moved by under 1 ms, which is the spread between runs. One run of the clock-open animation covered 52 frames instead of
142 and averaged 21 ms; its neighbours were 0.6 ms, so it is left out of the table. Boot did not change: Wi-Fi up in 3.6 s, sign-in 47 to 68 ms, home built in 1 to 2 ms,
start-up picture 1.11 s. Flash grew by 0.6 KB.

Internal RAM did change: **4 KB less free at the first log line, 5 KB less with the home screen shown, 7 KB less at the start of the benchmark**
(233 against 238 KB, 222 against 229 KB). The 4 KB is the TX ring (`applog::begin()` asks for 4096 bytes where the core makes 256), which
comes from internal RAM. The other 3 KB was not traced. The figure stays flat through the whole benchmark (no growth), and the lowest point seen since boot is 8 to 14 KB lower (194 to 197
against 203 to 209 KB). Internal RAM is the scarce one here (section 5), so the ring size is a choice, not a free default.

### 9.2 `env:prod`: every log off

`pio run -e prod -t upload` builds `env:panel` with `-DAPPLOG_LEVEL=0` (no `LOGx` line, and the core's 256-byte TX ring instead of 4 KB),
`-DCORE_DEBUG_LEVEL=0` (the Arduino core's `log_x` lines) and `-DLV_LOG_LEVEL=LV_LOG_LEVEL_NONE` (LVGL). Flash is 100 KB smaller (4,153,768 against
4,253,420 bytes); static RAM is 0.4 KB smaller. A 40 s capture after a reset printed nothing. Still printed: the boot ROM banner and the IDF's own
error lines. `APPLOG_LEVEL=1` keeps errors only (`LOGE`), 2 adds warnings.

The arguments of a `LOGx` call are evaluated at every level: several of them do the work (`g_client.call_service(...)` in the command logs,
`g_client.begin(...)`), so the macros are functions that return early, not empty macros. Taking the work out of the arguments is the cleaner fix and has
not been done.

