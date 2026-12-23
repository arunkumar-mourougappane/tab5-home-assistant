#pragma once
// The start-up screen (docs/design/07-provisioning.md section 2a; mockup boards "Start-up"): the same HUD as the About easter egg, drawn straight
// on the display with M5GFX before LVGL starts, so it costs no LVGL memory.
//
// Two things run independently of each other:
//   - the animation (the G U N D A M initials, the words typed in under them, the pulse of the stage in progress, the bars on the right) runs on
//     its own task on a fixed timeline, so a slow Wi-Fi join or a slow Home Assistant never holds it up;
//   - the stages (rows) are set by the start-up code as each finishes: set() and status() draw at once.
// Every drawing call takes one lock, so the two never draw at the same time. Rows, bars and the bottom line are drawn into an off-screen
// canvas and pushed in one piece, and the typed words are only ever added to, so nothing flickers.
//
// begin() starts the task and end() stops it; end() must be called before anything else draws (LVGL, the setup mode). Serial lines start
// with [boot]; no name, address or token is printed.
#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "screen_dump.h"

namespace live {
namespace boot {

inline constexpr uint32_t kBg = 0x030A10, kCyan = 0x5CE1FF, kText = 0xD6F3FB, kDim = 0x9FD7E6, kMuted = 0x6FB6CC, kOk = 0x4DFFB0, kWarn = 0xFFB547,
                          kBad = 0xFF6B6B, kEdge = 0x14485A, kTrack = 0x0E2A36, kCard = 0x04141C, kLetterDim = 0x1D4452, kPulse = 0x2A8FA6,
                          kInitial = 0x00E5FF,   // the big G U N D A M: the most saturated colour on the screen
                          kBtnEdge = 0x2A7A92, kBtnText = 0x9FE6F7, kBtnInk = 0x03212B;   // card buttons (typed uint32_t: a plain int literal is read as RGB565)

enum class Row { Display, Storage, Settings, Radio, Wifi, HomeAssistant, Profile, Devices, Count };
enum class State { Hidden, Working, Ok, Failed, Warn, Skipped, Waiting };
enum class Card { WifiDown, HaDown, TokenRefused };
enum class Action { TryNow, SetUp };

inline constexpr int kRows = (int)Row::Count;
inline constexpr const char* kWords[6] = {"GENERAL", "UNIFIED", "NETWORK", "DOMOTICS", "AUTOMATED", "MANAGEMENT"};
inline constexpr const char* kInitials = "GUNDAM";

// The timeline of the animation, in ms from begin(): initial i appears at kInitialAt + kInitialGap * i; from kLettersAt one more letter every kLetterGap.
inline constexpr uint32_t kInitialAt = 300, kInitialGap = 140, kLettersAt = 1300, kLetterGap = 45;
inline constexpr int kInitialX = 520;
// Layout (px). Text is 24 px or more (the project's floor is 22): the longest row, HOME ASSISTANT then CONNECTING, is 400 px wide.
inline constexpr int kRowX = 56, kRowW = 440, kRowH = 36, kRowPitch = 40, kRowTop = 118;
inline constexpr uint32_t kPulseMs = 5000;   // a pulse that runs longer than 5 s needs a way to stop it (WCAG 2.2.2); the row just stays lit
inline constexpr int kBarX = 930, kBarW = 290, kBarTrack = 280;
inline constexpr int kCardX = 506, kCardW = 412, kBtnH = 72;   // 72 px is the project's touch floor (6.2 mm)

struct Ui {
  std::string label[kRows], detail[kRows];
  State state[kRows] = {};
  uint32_t t0 = 0, last_pulse = 0, last_bars = 0;
  uint32_t since[kRows] = {};   // when each row started working: it pulses for 5 s, then stays lit
  bool pulse_on = true;
  int initials = 0;          // 0 to 6 drawn
  int letters[6] = {};       // letters of each word drawn after its initial
  int letters_total = 0;
  bool dimmed = false;
  std::string line, hint;
  uint32_t line_color = kCyan;
  // bars on the right: what is drawn, to push only what changed
  bool link_up = false;      // set by the start-up code (set_link): the radio is never asked from the animation task, its calls can block for seconds
  int link_rssi = 0;
  uint32_t last_tick = 0;
  int bar_pct[3] = {-1, -1, -1};
  char bar_val[3][20] = {};
  // the card, while one is up
  bool card_up = false;
  uint32_t card_color = kBad, card_t0 = 0, card_retry_ms = 0;
  int bar_x = 0, bar_y = 0, bar_w = 0, bar_px = 0;
  int card_box[4] = {};
  struct Btn { int x, y, w, h; Action a; } btn[2];
  int nbtn = 0;
  // task and lock
  SemaphoreHandle_t lock = nullptr;
  TaskHandle_t task = nullptr;
  volatile bool stop = false, stopped = true;
  M5Canvas *row_cv = nullptr, *bar_cv = nullptr, *bot_cv = nullptr;   // each exactly the size of what it draws: pushSprite sends all of it
  bool ready() const { return row_cv && bar_cv && bot_cv; }
};
inline Ui g;

struct Lock {
  Lock() { if (g.lock) xSemaphoreTakeRecursive(g.lock, portMAX_DELAY); }
  ~Lock() { if (g.lock) xSemaphoreGiveRecursive(g.lock); }
};

// ---- drawing helpers ---------------------------------------------------------------------------------------------------------------------
inline uint32_t text_bg = kBg;   // behind the letters; the card sets its own
inline void text(lgfx::LGFXBase& d, int x, int y, const char* s, const lgfx::IFont* f, uint32_t c, lgfx::textdatum_t datum = lgfx::top_left) {
  d.setFont(f);
  d.setTextDatum(datum);
  d.setTextColor(c, text_bg);
  d.drawString(s, x, y);
  d.setTextDatum(lgfx::top_left);
}
inline void text(int x, int y, const char* s, const lgfx::IFont* f, uint32_t c, lgfx::textdatum_t datum = lgfx::top_left) { text(M5.Display, x, y, s, f, c, datum); }

inline std::string cut(const std::string& s, size_t n = 24) { return s.size() > n ? s.substr(0, n - 1) + "..." : s; }

inline std::string upper(std::string s) {
  for (char& c : s) if (c >= 'a' && c <= 'z') c = (char)(c - 32);
  return s;
}

inline int row_y(int i) { return kRowTop + i * kRowPitch; }

inline void draw_frame() {
  auto& d = M5.Display;
  d.fillScreen(kBg);
  d.drawRect(14, 14, 1252, 692, kEdge);
  for (int i = 0; i < 4; i++) {   // corner brackets, 46 long and 4 thick
    const int x = i & 1 ? 1280 - 14 - 46 : 14, y = i & 2 ? 720 - 14 - 46 : 14;
    const int vx = i & 1 ? x + 42 : x, hy = i & 2 ? y + 42 : y;
    d.fillRect(vx, y, 4, 46, kCyan);
    d.fillRect(x, hy, 46, 4, kCyan);
  }
  text(64, 46, "GUNDAM TAB OS   /   START-UP", &fonts::DejaVu24, kMuted);
  text(1216, 46, "v0.3.0", &fonts::DejaVu24, kMuted, lgfx::top_right);
}

// A row: label left, status right, drawn off-screen and pushed whole.
inline void draw_row(int i) {
  const State s = g.state[i];
  M5Canvas& c = *g.row_cv;
  c.fillRect(0, 0, kRowW, kRowH, kBg);
  if (s != State::Hidden) {
    text(c, 8, 4, g.label[i].c_str(), &fonts::DejaVu24, kDim);
    uint32_t col = kOk;
    std::string t = g.detail[i];
    switch (s) {
      case State::Ok: col = kOk; if (t.empty()) t = "OK"; break;
      case State::Failed: col = kBad; break;
      case State::Warn: col = kWarn; break;
      case State::Skipped: col = kDim; if (t.empty()) t = "SKIPPED"; break;
      case State::Waiting: col = kDim; if (t.empty()) t = "-"; break;
      case State::Working: col = (g.pulse_on || millis() - g.since[i] >= kPulseMs) ? kCyan : kPulse; break;
      default: break;
    }
    text(c, kRowW - 8, 4, t.c_str(), &fonts::DejaVu24, col, lgfx::top_right);
  }
  c.pushSprite(&M5.Display, kRowX, row_y(i) - 4);
}

inline void draw_bars(bool force = false) {
  const uint32_t int_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), int_all = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
  const uint32_t ps_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM), ps_all = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
  const bool up = g.link_up;
  const int rssi = g.link_rssi;
  const char* names[3] = {"HEAP", "PSRAM", "LINK"};
  char val[3][20];
  int pct[3];
  uint32_t col[3] = {kCyan, kOk, up ? kOk : kBad};
  // What is in use, not what is free: the bar and the figure grow as the app takes memory.
  const uint32_t int_used = int_all - int_free, ps_used = ps_all - ps_free;
  snprintf(val[0], 20, "%u KB", (unsigned)(int_used / 1024));
  pct[0] = int_all ? (int)(100ull * int_used / int_all) : 0;
  snprintf(val[1], 20, "%.1f MB", ps_used / 1048576.0);
  pct[1] = ps_all ? (int)(100ull * ps_used / ps_all) : 0;
  if (up) snprintf(val[2], 20, "%d DBM", rssi); else snprintf(val[2], 20, "NONE");
  pct[2] = up ? std::max(4, std::min(100, 2 * (rssi + 100))) : 3;
  M5Canvas& c = *g.bar_cv;
  for (int i = 0; i < 3; i++) {
    if (!force && pct[i] == g.bar_pct[i] && !strcmp(val[i], g.bar_val[i])) continue;
    g.bar_pct[i] = pct[i];
    strcpy(g.bar_val[i], val[i]);
    c.fillRect(0, 0, kBarW, 56, kBg);
    text(c, 6, 4, names[i], &fonts::DejaVu24, kDim);
    text(c, kBarW - 4, 4, val[i], &fonts::DejaVu24, kDim, lgfx::top_right);
    c.fillRect(6, 36, kBarTrack, 12, kTrack);
    c.fillRect(6, 36, kBarTrack * pct[i] / 100, 12, col[i]);
    c.pushSprite(&M5.Display, kBarX, 114 + i * 70);
  }
}

inline void draw_bottom() {
  int done = 0;
  for (int i = 0; i < kRows; i++) if (g.state[i] == State::Ok || g.state[i] == State::Skipped) done++;
  M5Canvas& c = *g.bot_cv;
  c.fillRect(0, 0, 1168, 90, kBg);
  c.fillRect(8, 16, 1152, 10, kTrack);
  c.fillRect(8, 16, 1152 * done / kRows, 10, kCyan);
  text(c, 8, 42, g.line.c_str(), &fonts::DejaVu24, g.line_color);
  text(c, 1160, 42, g.hint.c_str(), &fonts::DejaVu24, kMuted, lgfx::top_right);
  c.pushSprite(&M5.Display, 56, 606);
}

// ---- the words ---------------------------------------------------------------------------------------------------------------------------
inline int baseline(int r) { return 190 + r * 76; }

// Where the rest of word r starts: right after its big initial, so the two read as one word.
inline int word_x(int r) {
  auto& d = M5.Display;
  const char ini[2] = {kInitials[r], 0};
  d.setFont(&fonts::DejaVu72);
  return kInitialX + d.textWidth(ini) + 8;
}

// The initial is drawn heavier than the font: the same glyph several times, a pixel or two apart.
inline void draw_initial(int r) {
  auto& d = M5.Display;
  const char ini[2] = {kInitials[r], 0};
  d.setFont(&fonts::DejaVu72);
  d.setTextDatum(lgfx::baseline_left);
  d.setTextColor(g.dimmed ? kLetterDim : kInitial);   // no background: the strokes overlap
  for (int dx = 0; dx < 3; dx += 2)
    for (int dy = 0; dy < 2; dy++) d.drawString(ini, kInitialX + dx, baseline(r) + dy);
  d.setTextDatum(lgfx::top_left);
}

// Letters [from, to) of word r (after its initial), each at the width of what precedes it.
inline void draw_letters(int r, int from, int to) {
  auto& d = M5.Display;
  const char* w = kWords[r] + 1;
  const int x0 = word_x(r);
  d.setFont(&fonts::DejaVu40);
  d.setTextDatum(lgfx::baseline_left);
  d.setTextColor(g.dimmed ? kLetterDim : kText, kBg);
  for (int k = from; k < to; k++) {
    const std::string pre(w, (size_t)k);
    const char ch[2] = {w[k], 0};
    d.drawString(ch, x0 + d.textWidth(pre.c_str()), baseline(r));
  }
  d.setTextDatum(lgfx::top_left);
}

// Everything drawn so far, again (the colours changed: a card is up, or gone).
inline void redraw_words() {
  M5.Display.fillRect(kInitialX - 10, 96, 390, 500, kBg);
  for (int r = 0; r < g.initials; r++) draw_initial(r);
  for (int r = 0; r < 6; r++) draw_letters(r, 0, g.letters[r]);
}

inline bool animation_done() { return g.initials >= 6 && g.letters_total >= 42; }

#ifdef BOOT_SHOT_MS
inline void shot() {
  static bool done = false;
  if (done || millis() - g.t0 < BOOT_SHOT_MS) return;
  done = true;
  dump_screen();
}
#else
inline void shot() {}
#endif

// One step of the animation: whatever the clock says should be on the screen by now.
inline void tick() {
  Lock lk;
  if (g.stop || !g.ready()) return;
  const uint32_t now = millis();
  const uint32_t age = now - g.t0;
  if (g.last_tick && now - g.last_tick > 250) Serial.printf("[boot] animation paused %u ms\n", (unsigned)(now - g.last_tick));
  g.last_tick = now;
  while (g.initials < 6 && age >= kInitialAt + kInitialGap * (uint32_t)g.initials) draw_initial(g.initials++);
  if (age >= kLettersAt) {
    const int target = (int)std::min<uint32_t>(42, (age - kLettersAt) / kLetterGap + 1);
    while (g.letters_total < target) {
      int r = 0;
      while (g.letters[r] >= (int)strlen(kWords[r]) - 1) r++;
      draw_letters(r, g.letters[r], g.letters[r] + 1);
      g.letters[r]++;
      g.letters_total++;
    }
  }
  if (now - g.last_pulse >= 500) {
    g.last_pulse = now;
    g.pulse_on = !g.pulse_on;
    for (int i = 0; i < kRows; i++) if (g.state[i] == State::Working) draw_row(i);
  }
  if (now - g.last_bars >= 1000) { g.last_bars = now; draw_bars(); }
  if (g.card_up && g.card_retry_ms) {   // the retry bar grows; it is never cleared and redrawn
    const int px = (int)std::min<uint64_t>(g.bar_w, (uint64_t)g.bar_w * (now - g.card_t0) / g.card_retry_ms);
    if (px > g.bar_px) {
      M5.Display.fillRect(g.bar_x + g.bar_px, g.bar_y, px - g.bar_px, 8, g.card_color);
      g.bar_px = px;
    }
  }
  shot();
}

inline void task_main(void*) {
  while (!g.stop) {
    tick();
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  g.stopped = true;
  vTaskDelete(nullptr);
}

// ---- the interface ---------------------------------------------------------------------------------------------------------------------
inline void begin() {
  g = Ui();
  g.lock = xSemaphoreCreateRecursiveMutex();
  static M5Canvas row(&M5.Display), bar(&M5.Display), bot(&M5.Display);
  for (M5Canvas* c : {&row, &bar, &bot}) { c->setColorDepth(16); c->setPsram(true); }
  row.createSprite(kRowW, kRowH);
  bar.createSprite(kBarW, 56);
  bot.createSprite(1168, 90);
  g.row_cv = &row; g.bar_cv = &bar; g.bot_cv = &bot;
  static const char* labels[kRows] = {"DISPLAY 1280x720", "STORAGE", "SETTINGS", "RADIO 2.4 GHZ", "WI-FI", "HOME ASSISTANT", "PROFILE", "DEVICES"};
  for (int i = 0; i < kRows; i++) g.label[i] = labels[i];
  g.t0 = millis();
  g.line = "STARTING";
  draw_frame();
  { Lock lk; draw_bars(true); draw_bottom(); }
  g.stop = false;
  g.stopped = false;
  xTaskCreatePinnedToCore(task_main, "boot_ui", 6144, nullptr, 1, &g.task, 0);
}

// Stops the animation and frees the canvas. Call it before anything else draws; calling it again does nothing.
inline void end() {
  if (!g.task) return;
  g.stop = true;
  for (int i = 0; i < 100 && !g.stopped; i++) delay(10);
  g.task = nullptr;
  Lock lk;
  for (M5Canvas** c : {&g.row_cv, &g.bar_cv, &g.bot_cv}) if (*c) { (*c)->deleteSprite(); *c = nullptr; }
}

inline void set(Row r, State s, const std::string& detail = "", const std::string& label = "") {
  Lock lk;
  if (!g.ready()) return;
  const int i = (int)r;
  if (s == State::Working && g.state[i] != State::Working) g.since[i] = millis();
  g.state[i] = s;
  g.detail[i] = detail;
  if (!label.empty()) g.label[i] = label;
  draw_row(i);
  draw_bottom();
  draw_bars();
}

// What the LINK bar shows. The start-up code calls it when it knows (after the join); never call it from the animation.
inline void set_link(bool up, int rssi) {
  Lock lk;
  if (!g.ready()) return;
  g.link_up = up;
  g.link_rssi = rssi;
  draw_bars();
}

inline void status(const std::string& line, uint32_t color, const std::string& hint) {
  Lock lk;
  if (!g.ready()) return;
  g.line = line;
  g.line_color = color;
  g.hint = hint;
  draw_bottom();
}

// For callers that wait: the animation has its own task and needs nothing from them; kept so a wait loop can name what it does.
inline void pump() { delay(1); }

// Waits until the animation has typed everything. The stages never wait for it, but the screen is not left before it is done.
inline void wait_animation(uint32_t extra_ms = 0) {
  while (!animation_done()) delay(20);
  delay(extra_ms);
}

inline std::vector<std::string> wrap(const std::string& s, int width, const lgfx::IFont* f) {
  auto& d = M5.Display;
  d.setFont(f);
  std::vector<std::string> lines;
  std::string cur, word;
  auto flush = [&] {
    if (cur.empty()) { cur = word; }
    else if (d.textWidth((cur + " " + word).c_str()) <= width) { cur += " " + word; }
    else { lines.push_back(cur); cur = word; }
    word.clear();
  };
  for (char ch : s) { if (ch == ' ') { if (!word.empty()) flush(); } else word += ch; }
  if (!word.empty()) flush();
  if (!cur.empty()) lines.push_back(cur);
  return lines;
}

// A failure card. Blocks until a button is pressed, until the retry time (24 s; none for a refused token) has passed, or until `done_now`
// (if given) returns true. Returns what to do. `name` is the network name or the address (cut to 24 characters here).
inline Action wait_card(Card kind, const std::string& name_in, bool (*done_now)() = nullptr) {
  auto& d = M5.Display;
  const std::string name = cut(name_in);
  std::string title, body, note, b1, b2;
  uint32_t color = kBad;
  uint32_t retry_ms = 24000;
  switch (kind) {
    case Card::WifiDown:
      title = "Can't join " + name;
      body = "Check that the router is on and in range. If you changed the Wi-Fi password, choose Set up again. The panel keeps trying.";
      note = "Trying again every 24 s";
      b1 = "Try now"; b2 = "Set up again";
      break;
    case Card::HaDown:
      title = "No answer from " + name;
      body = "The Wi-Fi works, but Home Assistant didn't answer. Check that it's running. The panel keeps trying and your layout is kept.";
      note = "Address changed? Set up again.";
      b1 = "Try now"; b2 = "Set up again";
      color = kWarn;
      break;
    case Card::TokenRefused:
      title = "Home Assistant refused the token";
      body = "That token was deleted or replaced. Create a new long-lived token in your profile, then choose Set up again. Your layout is kept.";
      note = "Takes about two minutes";
      b1 = "Set up again";
      retry_ms = 0;
      break;
  }
  {
    Lock lk;
    g.card_color = color;
    g.card_retry_ms = retry_ms;
    g.card_t0 = millis();
    g.bar_px = 0;
    if (!g.dimmed) { g.dimmed = true; redraw_words(); }

    const int x = kCardX, w = kCardW, pad = 30, tw = w - 2 * pad;
    const auto tl = wrap(title, tw, &fonts::DejaVu24);
    const auto bl = wrap(body, tw, &fonts::DejaVu24);
    const auto nl = wrap(note, tw, &fonts::DejaVu24);
    const int h = 26 + (int)tl.size() * 31 + 10 + (int)bl.size() * 31 + (retry_ms ? 44 : 6) + (kBtnH + 6) + (int)nl.size() * 31 + 23;
    const int y = std::max(104, 360 - h / 2 - 20);
    d.fillRect(x, y, w, h, kCard);
    text_bg = kCard;
    d.drawRect(x, y, w, h, color);
    d.drawRect(x + 1, y + 1, w - 2, h - 2, color);
    for (int r = 0; r < 6; r++) {   // a word behind the card that the card's top or bottom edge would cut is cleared: half a word looks like a fault
      const int top = baseline(r) - 58, bot = baseline(r) + 8;
      if (y > top && y < bot) d.fillRect(kInitialX - 10, top, 390, y - top, kBg);
      if (y + h > top && y + h < bot) d.fillRect(kInitialX - 10, y + h, 390, bot - (y + h), kBg);
    }
    int cy = y + 26;
    for (const std::string& l : tl) { text(x + pad, cy, l.c_str(), &fonts::DejaVu24, color); text(x + pad + 1, cy, l.c_str(), &fonts::DejaVu24, color); cy += 31; }
    cy += 10;
    for (const std::string& l : bl) { text(x + pad, cy, l.c_str(), &fonts::DejaVu24, kText); cy += 31; }
    if (retry_ms) {
      text(x + pad, cy + 4, "NEXT TRY", &fonts::DejaVu24, kMuted);
      g.bar_x = x + pad + 148;
      g.bar_y = cy + 12;
      g.bar_w = x + w - pad - g.bar_x;
      d.drawRect(g.bar_x - 2, g.bar_y - 2, g.bar_w + 4, 12, kBtnEdge);   // the outline gives the full length (3.8:1); the fill grows inside it
      d.drawRect(g.bar_x - 1, g.bar_y - 1, g.bar_w + 2, 10, kBtnEdge);
      d.fillRect(g.bar_x, g.bar_y, g.bar_w, 8, kTrack);
      cy += 44;
    } else {
      cy += 6;
    }
    g.nbtn = 0;
    int bx = x + pad;
    const std::string labels[2] = {b1, b2};
    for (int i = 0; i < 2; i++) {
      if (labels[i].empty()) continue;
      d.setFont(&fonts::DejaVu24);
      const int bw = d.textWidth(labels[i].c_str()) + 36;
      const bool primary = (kind == Card::TokenRefused) || i == 0;
      d.fillRect(bx, cy, bw, kBtnH, primary ? kCyan : kCard);
      if (!primary) d.drawRect(bx, cy, bw, kBtnH, kBtnEdge);
      d.setTextDatum(lgfx::middle_center);
      d.setTextColor(primary ? kBtnInk : kBtnText, primary ? kCyan : kCard);
      d.drawString(labels[i].c_str(), bx + bw / 2, cy + kBtnH / 2);
      d.setTextDatum(lgfx::top_left);
      g.btn[g.nbtn++] = {bx, cy, bw, kBtnH, (kind == Card::TokenRefused || i == 1) ? Action::SetUp : Action::TryNow};
      bx += bw + 12;
    }
    cy += kBtnH + 14;
    for (const std::string& l : nl) { text(x + pad, cy, l.c_str(), &fonts::DejaVu24, kMuted); cy += 31; }
    g.card_up = true;
    text_bg = kBg;
    g.card_box[0] = x; g.card_box[1] = y; g.card_box[2] = w; g.card_box[3] = h;
  }

  Action result = Action::TryNow;
  for (;;) {
    M5.update();
    const auto t = M5.Touch.getDetail();
    if (t.wasPressed()) {
      bool hit = false;
      for (int i = 0; i < g.nbtn && !hit; i++)
        if (t.x >= g.btn[i].x && t.x < g.btn[i].x + g.btn[i].w && t.y >= g.btn[i].y && t.y < g.btn[i].y + g.btn[i].h) { result = g.btn[i].a; hit = true; }
      if (hit) break;
    }
    if (done_now && done_now()) break;   // the thing the card is about has fixed itself
    if (retry_ms && millis() - g.card_t0 >= retry_ms) break;
    delay(20);
  }
  Lock lk;
  g.card_up = false;
  g.dimmed = false;
  d.fillRect(g.card_box[0], g.card_box[1], g.card_box[2], g.card_box[3], kBg);   // the card goes; the words come back in their colours
  redraw_words();
  return result;
}

}  // namespace boot
}  // namespace live
