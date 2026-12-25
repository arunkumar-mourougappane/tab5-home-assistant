#include "egg.h"

#include <Arduino.h>

#include <algorithm>
#include <cstring>

#include <esp_heap_caps.h>

#include "ui.h"

namespace {

// The start-up screen's palette (live/boot_screen.h), so the two read as one thing.
const lv_color_t kBg = lv_color_hex(0x030A10), kCyan = lv_color_hex(0x5CE1FF), kText = lv_color_hex(0xFFFFFF), kDim = lv_color_hex(0x9FD7E6),
                 kMuted = lv_color_hex(0x6FB6CC), kOk = lv_color_hex(0x4DFFB0), kEdge = lv_color_hex(0x14485A), kTrack = lv_color_hex(0x0E2A36),
                 kInitial = lv_color_hex(0x00E5FF);

// The timeline, in ms from the start.
constexpr uint32_t kArtFadeMs = 800;   // the picture, when there is one, fades in alone first; the rest starts after it
constexpr uint32_t kRowAt = 300, kRowGap = 240, kRowSettle = 200;         // a check appears, then shows its reading
constexpr uint32_t kInitialAt = 300, kInitialGap = 140;                   // G, U, N, D, A, M
constexpr uint32_t kBarAt = 400, kBarMs = 1000;                           // the readout bars grow
constexpr uint32_t kWordsAt = 1700, kWordGap = 700, kLetterGap = 50;      // each word, a letter at a time
constexpr uint32_t kExpansionAt = 5800, kReadyAt = 7000;
constexpr int kRowX = 64, kRowTop = 118, kRowPitch = 46, kRowW = 440;
constexpr int kInitialX = 520, kInitialTop = 100, kWordPitch = 76;
constexpr int kBarX = 930, kBarW = 290, kBarTrack = 280;

// The last line of the sequence. Kept as bytes, not text, and decoded only when it is shown.
constexpr unsigned char kTrace[] = {
    0x1F, 0x0C, 0x0B, 0x11, 0xE8, 0xF3, 0xCD, 0xCE, 0xB7, 0x8E, 0x24, 0x62,
    0x47, 0x64, 0xA0, 0xE5, 0xB8, 0x87, 0x72, 0x23, 0x03, 0xCB, 0xB9, 0x7E,
    0x62, 0x37, 0xDB, 0x85, 0x5C, 0x01, 0xC5, 0x93, 0x5B, 0xF2, 0xBC, 0x79,
    0x08, 0xD3,
};
void trace(char* out, size_t cap) {
  size_t i = 0;
  for (; i < sizeof kTrace && i + 1 < cap; i++) out[i] = (char)(kTrace[i] ^ ((0x5A + i * 7 + i * i) & 255));
  out[i] = 0;
}

struct Egg {
  EggInfo info;
  lv_obj_t *root = nullptr, *row_l[9] = {}, *row_v[9] = {}, *init[6] = {}, *word[6] = {}, *bar_fill[4] = {}, *bar_val[4] = {}, *bar_name[4] = {};
  lv_obj_t *expansion = nullptr, *prog = nullptr, *status = nullptr, *tag = nullptr;
  lv_timer_t* timer = nullptr;
  lv_obj_t* art = nullptr;
  lv_image_dsc_t art_dsc = {};
  uint16_t* art_px = nullptr;   // the picture, already mixed with the background: RGB565 in PSRAM
  bool art_full = false;
  uint32_t t0 = 0, lead = 0;   // lead: ms before the sequence proper (the picture's fade)
  int rows_shown = 0, rows_ticked = 0, inits = 0, letters[6] = {}, bar_px[4] = {-1, -1, -1, -1}, prog_px = -1;
  bool expansion_shown = false, ready = false;
};
Egg* g_egg = nullptr;

void destroy(void*) {
  if (!g_egg) return;
  if (g_egg->timer) lv_timer_delete(g_egg->timer);
  lv_obj_delete(g_egg->root);
  if (g_egg->art_px) heap_caps_free(g_egg->art_px);
  delete g_egg;
  g_egg = nullptr;
}
void tapped(lv_event_t*) { egg_close(); }

void tick(lv_timer_t*) {
  Egg& e = *g_egg;
  const EggInfo& in = e.info;
  const uint32_t age = in.reduced ? 100000u + e.lead : millis() - e.t0;
  if (e.art && !e.art_full) {   // the fade: opacity of an image that is already mixed with the background; at the end, fully opaque (the fast path)
    if (age >= kArtFadeMs) { e.art_full = true; lv_obj_set_style_image_opa(e.art, LV_OPA_COVER, 0); }
    else { const float a = (float)age / kArtFadeMs, k = 1.0f - (1.0f - a) * (1.0f - a) * (1.0f - a); lv_obj_set_style_image_opa(e.art, (lv_opa_t)(255 * k), 0); }
  }
  if (age < e.lead) return;
  const uint32_t el = age - e.lead;
  // checks: the name, then its reading
  while (e.rows_shown < in.nrows && el >= kRowAt + kRowGap * (uint32_t)e.rows_shown) lv_obj_remove_flag(e.row_l[e.rows_shown++], LV_OBJ_FLAG_HIDDEN);
  while (e.rows_ticked < e.rows_shown && el >= kRowAt + kRowGap * (uint32_t)e.rows_ticked + kRowSettle) lv_obj_remove_flag(e.row_v[e.rows_ticked++], LV_OBJ_FLAG_HIDDEN);
  while (e.inits < 6 && el >= kInitialAt + kInitialGap * (uint32_t)e.inits) {
    lv_obj_remove_flag(e.init[e.inits], LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(e.word[e.inits], LV_OBJ_FLAG_HIDDEN);
    e.inits++;
  }
  // readout bars grow together
  const uint32_t bt = el < kBarAt ? 0 : std::min<uint32_t>(kBarMs, el - kBarAt);
  for (int i = 0; i < in.nbars; i++) {
    const int px = (int)((uint64_t)kBarTrack * std::clamp(in.bars[i].pct, 0, 100) / 100 * bt / kBarMs);
    if (px == e.bar_px[i]) continue;
    e.bar_px[i] = px;
    lv_obj_set_width(e.bar_fill[i], std::max(px, 0));
    if (bt > 0) lv_obj_remove_flag(e.bar_val[i], LV_OBJ_FLAG_HIDDEN);
  }
  // the words, a letter at a time
  for (int r = 0; r < 6; r++) {
    const int len = (int)strlen(in.words[r]) - 1;
    const uint32_t start = kWordsAt + kWordGap * (uint32_t)r;
    const int n = el < start ? 0 : std::min<int>(len, (int)((el - start) / kLetterGap) + 1);
    if (n == e.letters[r]) continue;
    e.letters[r] = n;
    char buf[16] = {};
    memcpy(buf, in.words[r] + 1, (size_t)n);
    lv_label_set_text(e.word[r], buf);
  }
  if (!e.expansion_shown && el >= kExpansionAt) { e.expansion_shown = true; lv_obj_remove_flag(e.expansion, LV_OBJ_FLAG_HIDDEN); }
  const int px = (int)(1152ull * std::min<uint32_t>(el, kReadyAt) / kReadyAt);
  if (px != e.prog_px) { e.prog_px = px; lv_obj_set_width(e.prog, px); }
  if (!e.ready && el >= kReadyAt) {
    e.ready = true;
    lv_label_set_text(e.status, "SYSTEM READY");
    lv_obj_remove_flag(e.tag, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_color(e.status, kOk, 0);
    lv_timer_pause(e.timer);   // nothing moves any more
  }
}

}  // namespace

void egg_show(lv_obj_t* root, const EggInfo& info) {
  if (g_egg) return;
  g_egg = new Egg();
  Egg& e = *g_egg;
  e.info = info;
  e.root = ui_box(root, 0, 0, 1280, 720, kBg, 0);
  lv_obj_add_flag(e.root, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(e.root, tapped, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* r = e.root;

  if (info.art.w > 0 && info.art.rle) {   // the picture goes in first, so everything else is drawn over it
    const EggArt& a = info.art;
    e.art_px = (uint16_t*)heap_caps_malloc((size_t)a.w * a.h * 2, MALLOC_CAP_SPIRAM);
    if (e.art_px) {
      uint16_t lut[256];
      for (int v = 0; v < 256; v++) {
        uint32_t c = 0x030A10;
        if (v) {
          const int ink = v & 63, k = ink * 256 / 63 * a.peak_pct / 100;   // of 256
          const uint32_t t = a.tint[(v >> 6) % 3];
          c = 0;
          for (int sh = 16; sh >= 0; sh -= 8) {
            const int b = (0x030A10 >> sh) & 255, f = (t >> sh) & 255;
            c |= (uint32_t)(b + (f - b) * k / 256) << sh;
          }
        }
        lut[v] = (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
      }
      uint16_t* out = e.art_px;
      uint16_t* const end = out + (size_t)a.w * a.h;
      for (unsigned long i = 0; i < a.rle_len && out < end; i++) {
        const unsigned char v = a.rle[i];
        if (v == 0) { unsigned n = a.rle[++i]; while (n-- && out < end) *out++ = lut[0]; }
        else *out++ = lut[v];
      }
      e.art_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
      e.art_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
      e.art_dsc.header.w = (uint32_t)a.w;
      e.art_dsc.header.h = (uint32_t)a.h;
      e.art_dsc.header.stride = (uint32_t)a.w * 2;
      e.art_dsc.data_size = (uint32_t)a.w * a.h * 2;
      e.art_dsc.data = (const uint8_t*)e.art_px;
      e.art = lv_image_create(r);
      lv_image_set_src(e.art, &e.art_dsc);
      lv_obj_set_pos(e.art, (1280 - a.w) / 2, (720 - a.h) / 2);
      lv_obj_remove_flag(e.art, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_set_style_image_opa(e.art, info.reduced ? LV_OPA_COVER : 0, 0);
      e.art_full = info.reduced;
      e.lead = info.reduced ? 0 : kArtFadeMs;
    }
  }
  lv_obj_t* frame = ui_box(r, 14, 14, 1252, 692, kBg, 0);
  lv_obj_set_style_bg_opa(frame, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(frame, 2, 0);
  lv_obj_set_style_border_color(frame, kEdge, 0);
  for (int i = 0; i < 4; i++) {   // corner brackets, 46 long and 4 thick
    const int x = i & 1 ? 1280 - 14 - 46 : 14, y = i & 2 ? 720 - 14 - 46 : 14;
    ui_box(r, i & 1 ? x + 42 : x, y, 4, 46, kCyan, 0);
    ui_box(r, x, i & 2 ? y + 42 : y, 46, 4, kCyan, 0);
  }
  ui_label(r, info.title, &tab5_inter_m_26, kMuted, 64, 36);
  lv_obj_t* ver = ui_label(r, info.version, &tab5_inter_m_26, kMuted, 0, 36);
  lv_obj_align(ver, LV_ALIGN_TOP_RIGHT, -64, 36);

  for (int i = 0; i < info.nrows && i < 9; i++) {
    const int y = kRowTop + i * kRowPitch;
    e.row_l[i] = ui_label(r, info.rows[i].name, &tab5_inter_m_26, kDim, kRowX, y);
    e.row_v[i] = ui_label(r, info.rows[i].value, &tab5_inter_b_26, kOk, kRowX + kRowW - 200, y);
    lv_obj_set_size(e.row_v[i], 200, 34);
    lv_obj_set_style_text_align(e.row_v[i], LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_add_flag(e.row_l[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(e.row_v[i], LV_OBJ_FLAG_HIDDEN);
  }
  for (int i = 0; i < 6; i++) {
    const int y = kInitialTop + i * kWordPitch;
    char ini[2] = {info.initials[i], 0};
    e.init[i] = ui_label(r, ini, &tab5_inter_b_56, kInitial, kInitialX, y);
    lv_obj_update_layout(e.init[i]);
    e.word[i] = ui_label(r, "", &tab5_inter_b_40, kText, kInitialX + lv_obj_get_width(e.init[i]) + 6, y + 14);
    lv_obj_add_flag(e.init[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(e.word[i], LV_OBJ_FLAG_HIDDEN);
  }
  for (int i = 0; i < info.nbars && i < 4; i++) {
    const int y = 114 + i * 70;
    e.bar_name[i] = ui_label(r, info.bars[i].name, &tab5_inter_m_26, kDim, kBarX + 6, y);
    e.bar_val[i] = ui_label(r, info.bars[i].value, &tab5_inter_m_26, kDim, kBarX + kBarW - 204, y);
    lv_obj_set_size(e.bar_val[i], 200, 34);
    lv_obj_set_style_text_align(e.bar_val[i], LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_add_flag(e.bar_val[i], LV_OBJ_FLAG_HIDDEN);
    ui_box(r, kBarX + 6, y + 40, kBarTrack, 12, kTrack, 0);
    e.bar_fill[i] = ui_box(r, kBarX + 6, y + 40, 0, 12, kCyan, 0);
  }
  e.expansion = ui_label(r, info.expansion, &tab5_inter_m_22, kMuted, kInitialX, 100 + 6 * kWordPitch + 4);
  lv_obj_set_width(e.expansion, 740);   // one line at 22 px (about 640 px); 26 px wrapped onto the progress bar
  lv_obj_add_flag(e.expansion, LV_OBJ_FLAG_HIDDEN);

  {
    char buf[48];
    trace(buf, sizeof buf);
    e.tag = ui_label(r, buf, &tab5_inter_m_22, kMuted, 330, 653);   // the bottom row, between SYSTEM READY and the tap hint
    lv_obj_add_flag(e.tag, LV_OBJ_FLAG_HIDDEN);
  }
  ui_box(r, 64, 622, 1152, 10, kTrack, 0);
  e.prog = ui_box(r, 64, 622, 0, 10, kCyan, 0);
  e.status = ui_label(r, "RUNNING CHECKS", &tab5_inter_m_26, kCyan, 64, 650);
  lv_obj_t* hint = ui_label(r, "TAP ANYWHERE TO CLOSE", &tab5_inter_m_26, kMuted, 0, 650);
  lv_obj_align(hint, LV_ALIGN_TOP_RIGHT, -64, 650);

  e.t0 = millis();
  e.timer = lv_timer_create(tick, 33, nullptr);   // one timer for all of it, as the tile motion does
  tick(nullptr);
}

bool egg_open() { return g_egg != nullptr; }
void egg_close() { if (g_egg) lv_async_call(destroy, nullptr); }
