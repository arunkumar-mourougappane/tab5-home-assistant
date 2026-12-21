# Fonts, glyphs and icons

Question: do the fonts that ship with the Tab5 toolchain cover the design, or do we need our own?

**Answer: we need our own.** Neither M5GFX's bundled fonts nor LVGL's built-in Montserrat cover the
punctuation the mockups use, neither has a second weight, and neither has digits that keep a ticking
clock from jittering. The mockup text is also too small for this panel (see
[Text size](#text-size-is-the-bigger-problem)). That needs deciding before any font is generated.

## What was checked

| Check | Method | Result |
|---|---|---|
| M5GFX GFXFF / DejaVu / Roboto Thin / Orbitron | Read the `GFXfont` headers in `.pio/libdeps/tab5/M5GFX` | **Verified.** First/last glyph is `0x20`–`0x7E` (`0x7D` for Roboto Thin). ASCII only |
| M5GFX IPA Gothic / Mincho (`lgfxJapanGothic_*`, 8–40 px) | Parsed the U8g2 tables with the same lookup M5GFX uses (`U8g2font::getGlyph`) | **Verified** on `gothic_8`, `gothic_p_16`, `gothic_24`, `gothic_p_24`, `mincho_24`. Identical coverage on all five (table below) |
| M5GFX efont (`efontJA_16`) | Same parser | **Verified.** Wide coverage, fixed bitmap sizes only |
| M5GFX smooth-font loading | `LGFXBase::loadFont(const uint8_t*)` and the file overloads exist; format is VLW | **Verified in the header.** Not run on a device |
| LVGL built-in Montserrat | Read `Opts:` line and cmaps in `lv_font_montserrat_*.c` (LVGL 9.6.1) | **Verified.** Range `0x20-0x7F,0xB0,0x2022` plus 63 FontAwesome symbols |
| LVGL 9.6.1 + M5Unified + tiny_ttf builds for the Tab5 | Scratch PlatformIO project outside the repo, `pio run` | **Verified.** Builds; 731 KB flash (11% of the 6.25 MB slot). Nothing was flashed or drawn |
| Digit widths in Montserrat | Read `adv_w` for glyphs `0`–`9` | **Verified.** See [Tabular digits](#tabular-digits) |
| Inter 4.1 glyph coverage, licence, tabular digits, subset size | Downloaded `Inter-4.1.zip` (33.7 MB, rsms/inter release v4.1); read the static TTFs with `fontTools` | **Verified**, see [Inter 4.1 findings](#inter-41-findings) |
| Rendering speed of any option on the Tab5 | Not measured | **Unverified.** Milestone M0 |

## Glyphs the on-device screens need

Pulled from the three mockup files (what is on screen, not the spec page):

`° ³ µ · – ’ “ ” • … → − ✓`

`·` is used 67 times as a separator, so it is not optional. Entity names come from Home Assistant and
can contain any Unicode (accents, CJK, emoji), so there is also a runtime-text problem separate from
the fixed UI strings.

| Glyph | M5GFX DejaVu / GFXFF | M5GFX IPA Gothic | M5GFX efont 16 | LVGL Montserrat |
|---|---|---|---|---|
| `°` | no | yes | yes | yes |
| `³` | no | yes | yes | no |
| `µ` | no | no | no | no |
| `·` | no | yes | yes | **no** |
| `–` (en dash) | no | no | yes | no |
| `’ “ ”` | no | yes | yes | no |
| `•` | no | no | yes | yes |
| `…` | no | yes | yes | no |
| `→` | no | yes | yes | no |
| `−` (minus) | no | no | yes | no |
| `✓` | no | no | yes | no |
| Accents (`é ü`) | no | yes | yes | no |

M5GFX's efont has the glyphs but only as fixed-size bitmap fonts (10 to 24 px) with no weight control,
which is what makes it unusable for the UI. `µ` is missing everywhere; it is only needed for `µg/m³`
air-quality units, which can be spelled `ug/m3` or drawn from a font that has it.

## Why neither built-in set is enough

| Need (from the mockups) | M5GFX | LVGL Montserrat |
|---|---|---|
| Glyphs above | partly, and only in tiny fixed sizes | no (`·` `–` `…` `→` `−` `’` `“` `”` missing) |
| Weights 500 / 600 / 700 | one weight, plus synthetic bold on efont | Medium only |
| About 18 sizes up to 52 px, plus 210 px clock | a handful of fixed sizes, nothing above 72 px | even sizes 8–48 only, nothing above 48 |
| Tabular digits for the clock | DejaVu digits are tabular (verified: every digit advances 16 px at 24, 47 px at 72), but ASCII-only and 72 px max | no (below) |
| About 35 distinct icons plus UI chrome | none | 63 FontAwesome symbols, a fixed set that does not match the mockup icons |
| Arbitrary Unicode device names | CJK via IPA/efont, bitmap sizes only | Source Han Sans SC 14/16 (a fixed subset of about 1,000 hanzi and kana), DejaVu Persian/Hebrew |

### Tabular digits

Montserrat's digits are proportional. At 24 px the advance of `0` is 16.0 px and of `1` is 8.9 px; at
48 px it is 32.0 px against 17.8 px. A clock built from this font shifts sideways every second. The
mockups use `font-variant-numeric: tabular-nums` in 10 places for this reason.

Neither `stb_truetype` (LVGL tiny_ttf) nor `lv_font_conv` applies OpenType `tnum`, so "Inter with
`tnum`" cannot be reproduced on the device by switching the feature on. Options:

1. Put each clock digit in its own fixed-width cell (works with any font, no font research needed).
2. Bake tabular digits into the generated font. Inter's default digits are proportional but the font has a
   `tnum` feature with ten `.tf` glyphs that all advance 1327 units (Medium) or 1324 (Bold). Pointing the
   digit codepoints at those glyphs before conversion gives tabular digits with no runtime feature support
   (**verified**, see below). DejaVu Sans is also tabular by default (the M5GFX copies have identical
   advances), but it is ASCII-only in M5GFX and looks nothing like the mockups.

Option 1 is the safe default. It also covers every live number that changes (temperature, power),
not just the clock.

## Text size is the bigger problem

The panel is 1280×720 on 5 in, about 294 ppi (1 px = 0.087 mm). A browser showing the mockup at 1:1
puts a CSS pixel at roughly 0.26 mm, so everything looks about three times larger than it will on the
device.

| Mockup size | Physical em on Tab5 | Android equivalent |
|---|---|---|
| 14 px | 1.2 mm | 7.6 sp |
| 18 px | 1.6 mm | 9.8 sp |
| 20 px | 1.7 mm | 10.9 sp |
| 22 px | 1.9 mm | 12 sp (Android's smallest recommended text) |
| 26 px | 2.2 mm | 14 sp (Material body medium) |

(1 dp = 1/160 in = 1.84 px on this panel, so 12 sp is 22 px.)

In the dashboard mockup, 29 of 81 font-size declarations (35%) are below 20 px, and 25 of 97 (25%) in
provisioning. Most of that is secondary text on tiles: room, state, units, timestamps. On a wall-mounted
or desk-stand panel read from 50 cm or more, that is too small. This is a measurement, not a taste call.
It matches the touch-target finding in the UX spec, where targets also had to be sized in millimetres,
not CSS pixels.

**Recommendation:** raise the minimum to 22 px and use a small scale instead of the 18 sizes in the
mockups:

| Role | Size | Weight | Notes |
|---|---|---|---|
| Caption / unit | 22 | 500 | Smallest text on the device |
| Body / tile state | 26 | 500 | |
| Label / tile name | 26 | 700 | Same face as body, bold |
| Title | 32 | 700 | Sheet and section titles |
| Headline | 40 | 700 | Room names, big values |
| Display | 56 | 700 | Sheet value readout |
| Clock | 210 | 500 | Ambient mode only: digits, `:`, `AM`, `PM`, space |

That is two weights at five text sizes (22 to 56), plus one clock face. The tile layouts in the
mockups were re-flowed to this scale (done in design spec v0.2): rail 136 px, tiles 3 per row and 148 px tall,
shorter copy, two-line scene shortcuts. Only these six sizes appear in the device mockups.

## Recommended approach

**Generated LVGL bitmap fonts, one family in two weights, plus an icon font.**

1. **Family.** Inter 4.1, since the mockups use it. Licence is SIL OFL 1.1 (read from the release's
   `LICENSE.txt`), which allows embedding; ship the licence text with the firmware. Use the static
   `Inter-Medium.ttf` and `Inter-Bold.ttf` from the release's `extras/ttf/`, not the variable font, because
   neither `stb_truetype` nor `lv_font_conv` handles variable fonts. Every glyph the mockups use is present,
   including `✓` and `µ`.
2. **Generation.** `lv_font_conv` at 4 bpp, with the range limited to ASCII, Latin-1, and the
   punctuation, arrow and minus codepoints above. Compile into flash as C arrays, or write `.bin`
   fonts to LittleFS if rebuilds get slow.
3. **The 210 px clock face** holds digits, `:`, `A`, `M`, `P` and space only, which keeps it small. The 56 px face stays full Latin (the mockups use it for a headline as well as readouts).
4. **Icons.** Generate an icon font from an open icon set (Lucide and Material Symbols are the usual picks;
   their licences are from memory, so confirm before use) with the ~50 icons the UI needs, mapped to private-use
   codepoints, chained as a fallback of the text fonts. LVGL's built-in FontAwesome subset does not
   cover this. Replace the `✓` inside text values with an icon rather than needing the glyph.
5. **Names from Home Assistant.** Set `fallback` on the text font to a second face covering what the
   main subset lacks. Cheapest first step: Latin Extended and Cyrillic via a larger subset of the same
   family; CJK only if you have such names, via LVGL's `source_han_sans_sc_16_cjk` or `tiny_ttf` from a
   file in LittleFS. Anything still missing renders as LVGL's placeholder box, so show the name
   truncated rather than blank.

### Cost estimate (not measured)

Calibration from the built-in fonts, ASCII plus two glyphs at 4 bpp, uncompressed: 24 px = 9.5 KB,
48 px = 36 KB, roughly `0.0165 × size²` bytes. Latin-1 and punctuation about double that.

| Item | Estimate |
|---|---|
| Sizes 22, 26, 32, 40, 56 × 2 weights, Latin-1 + punctuation | about 0.45 MB |
| Clock 210 px, about 15 glyphs | about 190 KB |
| Icon font, ~50 glyphs at 2–3 sizes | about 100 KB |
| Total | about 0.8 MB, about 12% of the 6.25 MB app slot |

RAM is not an issue: glyph bitmaps are read from flash. If you later add `tiny_ttf` for fallback
names, it rasterises on demand into a cache you size (`cache_size` argument to
`lv_tiny_ttf_create_*_ex`); that CPU cost is **unmeasured**.

## Rejected options

- **M5GFX built-in fonts + `setTextSize` scaling.** Pixelated, no `·`, no weights.
- **M5GFX VLW smooth fonts.** Works in the header, but it ties the UI to M5GFX text drawing, which the
  architecture already moves away from.
- **LVGL Montserrat as is.** Quickest, but the glyph gaps hit the most common separator and the
  proportional digits break the clock. Fine for the M0 spike; not for the product.
- **`tiny_ttf` for everything.** One font object per size and weight, rasterises at runtime, no OpenType
  features. Keep it as the optional fallback only.
- **FreeType via LVGL.** Heavier than the problem needs. Revisit if user-selectable fonts ever matter.

## Still to verify

1. Convert the baked, subset Inter TTFs to LVGL bitmap fonts with `lv_font_conv` (not installed here yet)
   and measure the C-array sizes against the estimate above.
2. Decide Inter vs Inter Display for the 40 and 56 px sizes (see findings).
3. On the device: text rendering speed with a full-screen redraw, and legibility of 22 px text at
   arm's length on the real panel (milestone M0).
4. Whether the unit's panel revision changes anything about text rendering (it should not).

## Inter 4.1 findings

Source: `Inter-4.1.zip` from the rsms/inter GitHub release v4.1 (33.7 MB). Files checked: `extras/ttf/`
`Inter-Medium.ttf`, `Inter-Bold.ttf`, `InterDisplay-Medium.ttf`, `InterDisplay-Bold.ttf`, read with
`fontTools` 4.69.1. All four have the same character coverage.

- **Licence:** SIL Open Font License 1.1 (`LICENSE.txt` in the zip).
- **Every non-ASCII character in the two device mockups is present:** `° ³ µ · – ’ “ ” • … → −`. The
  earlier list also needed `✓ ×`; both present, as are `é ü`.
- **Ranges (Medium):** Latin-1 supplement 95 of 128 (the 33 missing are the `U+0080–009F` control codes
  and soft hyphen, so effectively complete), Latin Extended-A 127 of 128, Cyrillic 248 of 256, Greek 105 of
  144, arrows 28 of 112, dingbats 13 of 192, emoji 2 of 2048, CJK none. Home Assistant names in
  Latin, Cyrillic or Greek will render; CJK and emoji still need the fallback font described above.
- **Tabular digits:** default `0`–`9` advance 1322, 850, 1262, 1284, 1344, 1235, 1290, 1170, 1289, 1290 units
  (em = 2048), so `1` is 36 % narrower than `0`. The `.tf` glyphs are all 1327 (Medium) and 1324 (Bold).
  A test build that remapped the digit codepoints to `.tf` gave ten identical advances.
- **Subset size:** `Inter-Medium.ttf` is 407 KB whole. Subset to ASCII, Latin-1, `– ’ “ ” • … ← ↑ → ↓ − ✓` and
  `kern` only, it is 226 glyphs and 42 KB (40 KB with baked tabular digits). That is the TTF input, not the
  bitmap output.
- **Inter Display** (the optical size drawn for large text) is in the same release. Its default digits are
  proportional too (advances 761 to 1332 units) and it also has `.tf` glyphs; worth trying for 40 and 56 px headings and the 210 px
  clock, but I have not compared the two visually at those sizes.

Not verified: the `lv_font_conv` output size and how the baked digits look rendered at 22 px on the panel.
