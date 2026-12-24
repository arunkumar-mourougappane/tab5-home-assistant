#pragma once
// The token scan screen (docs/design/07-provisioning.md section 9, docs/design/03-ux-spec.md "Scan the token's QR code on the panel").
// Shown from the start-up card "Home Assistant refused the token": the front camera looks for the QR code Home Assistant shows for a new
// long-lived token, the picture freezes on the frame that was read with brackets round the code, and run() returns the token text.
// Drawn straight on the display with M5GFX, like the start-up screen, before LVGL starts: boot::end() must have been called.
//
// Things this depends on (all found with env:camtest, see section 9):
//   - the camera is an SC202CS on the internal I2C bus, which M5Unified owns (touch, clock, IO expanders). run() takes the bus over for
//     esp_video, so afterwards NOTHING that uses it works: no touch, no RTC. esp_video has no deinit in this IDF, so the caller restarts
//     the panel whatever happens. Cancel is therefore read from the touch controller's interrupt pin, not through the bus.
//   - the sensor is mounted upside down: the picture and the code's corners are rotated 180 degrees for the screen (the decoder doesn't care).
//   - the format is RGB565; the green channel is the grey the decoder gets (the YUV420 format came out checkered).
//   - ZXing-cpp (lib/zxing) decodes about 1 frame in 4 on core 0 (0.7 s with a code in view, up to 1.5 s on an empty scene); quirc could not
//     read Home Assistant's code (it has a logo in the middle).
// Screens (mockups C1 to C12 in the "provisioning stages" canvas, docs/design/03-ux-spec.md): intro() asks the person to get the token
// ready (touch works there), run() shows the camera picture with a viewfinder, a four-step list, a countdown ring and the cancel note, and
// show() puts a result card over the dimmed picture. The picture is composed in a sprite so overlays (corners, brackets, hint bar) are
// drawn into it before it is pushed: nothing flickers on the live picture.
// Serial lines start with [scan]; the token is never printed, only its length.
#include <Arduino.h>
#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <esp_video_device.h>
#include <esp_video_init.h>
#include <fcntl.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

#include "ReadBarcode.h"
#include "boot_screen.h"
#include "token.h"

namespace live {
namespace scan {

enum class Outcome { Token, Cancelled, TimedOut, NoCamera };

inline constexpr int kPicX = 20, kPicY = 150, kPicW = 960, kPicH = 540;   // the camera picture, 4:3 of the sensor's 1280 x 720 shown at 75 %
inline constexpr int kColX = 1000, kColW = 260;                            // the text column to its right
inline constexpr int kCancelPin = 23;                                      // GT911/ST touch controller interrupt (M5GFX board data for the Tab5)
inline constexpr int kBufs = 2;                                            // more only adds lag
inline constexpr uint32_t kFreezeMs = 1400;

namespace d {

struct Buf { void* p = nullptr; size_t len = 0; };

struct S {
  int fd = -1;
  int w = 0, h = 0;
  Buf buf[kBufs];
  uint8_t* gray = nullptr;     // the newest frame
  uint8_t* snap = nullptr;     // the frame the decoder is working on
  uint8_t* frozen = nullptr;   // the frame a token was read from
  uint16_t* prev = nullptr;    // the picture as drawn
  int quad[8] = {};            // corners of the code in camera pixels
  volatile bool snap_ready = false, snap_taken = true;
  volatile int found = 0;      // 0 nothing yet, 1 a token, 2 a code that is not a token
  volatile uint32_t found_at = 0;
  volatile uint32_t decoded = 0, with_code = 0;   // frames the decoder looked at, and frames in which it found a code (for the log)
  volatile bool stop = false, stopped = true;
  std::string token;           // set when found == 1
  TaskHandle_t task = nullptr;
  int cx = 0, cy = 0, cw = 0, ch = 0;   // the result card, in display pixels
  int icon_x = 0, icon_y = 0;           // its icon (the spinner turns there)
  uint32_t spun_at = 0, spin_t0 = 0;
};
inline S s;

// ---- drawing ---------------------------------------------------------------------------------------------------------------------------
template <typename G> inline void put_on(G& g, int x, int y, const char* t, const lgfx::IFont* f, uint32_t c, uint32_t bg) {
  g.setFont(f);
  g.setTextColor(c, bg);
  g.setTextDatum(lgfx::top_left);
  g.drawString(t, x, y);
}
inline void put(int x, int y, const char* t, const lgfx::IFont* f, uint32_t c) { put_on(M5.Display, x, y, t, f, c, boot::kBg); }

// the same bold-by-double-strike the start-up cards use for titles
template <typename G> inline void put_bold_on(G& g, int x, int y, const char* t, const lgfx::IFont* f, uint32_t c, uint32_t bg) {
  put_on(g, x, y, t, f, c, bg);
  put_on(g, x + 1, y, t, f, c, bg);
}
inline void put_bold(int x, int y, const char* t, const lgfx::IFont* f, uint32_t c) { put_bold_on(M5.Display, x, y, t, f, c, boot::kBg); }

inline void hud_corners() {   // the cyan corner marks of the start-up screen
  auto& g = M5.Display;
  for (int k = 0; k < 4; ++k) {
    const int dx = (k & 1) ? -1 : 1, dy = (k & 2) ? -1 : 1;
    const int x = (k & 1) ? 1258 : 22, y = (k & 2) ? 698 : 22;
    g.fillRect(dx > 0 ? x : x - 4, dy > 0 ? y : y - 46, 4, 46, boot::kCyan);
    g.fillRect(dx > 0 ? x : x - 46, dy > 0 ? y : y - 4, 46, 4, boot::kCyan);
  }
}

template <typename G> inline void dashed_rect(G& g, int x, int y, int w, int h, uint32_t c) {
  for (int i = 0; i < w; i += 14) { const int l = std::min(8, w - i); g.fillRect(x + i, y, l, 2, c); g.fillRect(x + i, y + h - 2, l, 2, c); }
  for (int i = 0; i < h; i += 14) { const int l = std::min(8, h - i); g.fillRect(x, y + i, 2, l, c); g.fillRect(x + w - 2, y + i, 2, l, c); }
}

// the circle glyphs, drawn the same way in the step list and in the result card
template <typename G> inline void glyph_check(G& g, int cx, int cy, float k, uint32_t c) {
  g.drawWideLine(cx - 9 * k, cy + 0 * k, cx - 2 * k, cy + 8 * k, 2.5f * k, c);
  g.drawWideLine(cx - 2 * k, cy + 8 * k, cx + 10 * k, cy - 8 * k, 2.5f * k, c);
}
template <typename G> inline void glyph_x(G& g, int cx, int cy, float k, uint32_t c) {
  g.drawWideLine(cx - 8 * k, cy - 8 * k, cx + 8 * k, cy + 8 * k, 2.5f * k, c);
  g.drawWideLine(cx - 8 * k, cy + 8 * k, cx + 8 * k, cy - 8 * k, 2.5f * k, c);
}

// the heading and the two instruction lines (the same on every screen of the scan)
inline void header() {
  put(72, 22, "Scan a new token", &fonts::DejaVu40, boot::kText);
  put(72, 76, "Show the token's QR code on your computer.", &fonts::DejaVu24, boot::kText);
  put(72, 108, "Hold the panel 20 to 40 cm away, whole code in the picture, steady.", &fonts::DejaVu24, boot::kMuted);
}

// The four steps down the right: 'D' done, 'A' active, 'T' still to do, 'F' failed.
inline void steps(const char* st) {
  static const char* names[4] = {"Show the code", "Read the code", "Check with Home Assistant", "Save the token"};
  auto& g = M5.Display;
  g.fillRect(kColX, kPicY, kColW, 296, boot::kBg);
  for (int i = 0; i < 4; ++i) {
    const int y = kPicY + i * 74, cx = kColX + 20, cy = y + 20;
    const char c = st[i];
    const uint32_t col = c == 'D' ? boot::kOk : c == 'F' ? boot::kBad : c == 'A' ? boot::kCyan : boot::kMuted;
    if (c == 'T') { g.fillCircle(cx, cy, 20, col); g.fillCircle(cx, cy, 17, boot::kBg); } else g.fillCircle(cx, cy, 20, col);
    if (c == 'D') glyph_check(g, cx, cy, 1.0f, boot::kBtnInk);
    else if (c == 'F') glyph_x(g, cx, cy, 1.0f, boot::kBtnInk);
    else { char n[2] = {char('1' + i), 0}; g.setTextDatum(lgfx::middle_center); g.setFont(&fonts::DejaVu18); g.setTextColor(c == 'A' ? boot::kBtnInk : col, c == 'A' ? col : boot::kBg); g.drawString(n, cx, cy); g.setTextDatum(lgfx::top_left); }
    if (i < 3) g.fillRect(kColX + 19, y + 44, 2, 26, c == 'D' ? boot::kOk : boot::kEdge);
    int ly = y - 2;
    for (const std::string& l : boot::wrap(names[i], kColW - 56, &fonts::DejaVu24)) {
      if (c == 'T') put(kColX + 56, ly, l.c_str(), &fonts::DejaVu24, boot::kMuted); else if (c == 'A') put_bold(kColX + 56, ly, l.c_str(), &fonts::DejaVu24, boot::kText); else put(kColX + 56, ly, l.c_str(), &fonts::DejaVu24, boot::kText);
      ly += 28;
    }
  }
}

// The countdown ring and its label, under the steps. `left` of `total` seconds.
inline void ring(uint32_t left, uint32_t total) {
  auto& g = M5.Display;
  const int x = kColX, y = 436, cx = x + 55, cy = y + 55;
  g.fillRect(x, y, kColW, 110, boot::kBg);
  g.fillArc(cx, cy, 42, 50, 0, 360, boot::kTrack);
  if (left > 0) {
    const float sweep = 360.0f * std::min(left, total) / total;
    const float a0 = 270.0f, a1 = a0 + sweep;
    if (a1 <= 360.0f) g.fillArc(cx, cy, 42, 50, a0, a1, boot::kCyan);
    else { g.fillArc(cx, cy, 42, 50, a0, 360, boot::kCyan); g.fillArc(cx, cy, 42, 50, 0, a1 - 360.0f, boot::kCyan); }
  }
  char n[8];
  snprintf(n, sizeof n, "%lu", (unsigned long)left);
  g.setFont(&fonts::DejaVu40);
  g.setTextDatum(lgfx::middle_center);
  g.setTextColor(boot::kCyan, boot::kBg);
  g.drawString(n, cx, cy);
  g.drawString(n, cx + 1, cy);
  g.setTextDatum(lgfx::top_left);
  put(x + 124, y + 20, "seconds", &fonts::DejaVu24, boot::kMuted);
  put(x + 124, y + 48, "left", &fonts::DejaVu24, boot::kMuted);
}

inline void cancel_box(bool on) {
  auto& g = M5.Display;
  const int x = kColX, y = 618, w = kColW, h = 72;
  g.fillRect(x, y, w, h, boot::kBg);
  if (!on) return;
  g.drawRect(x, y, w, h, boot::kBtnEdge);   // drawn as a button, but the whole screen is the target: with the camera on the touch controller can't give a position
  g.drawRect(x + 1, y + 1, w - 2, h - 2, boot::kBtnEdge);
  g.setTextDatum(lgfx::middle_center);
  g.setFont(&fonts::DejaVu24);
  g.setTextColor(boot::kBtnText, boot::kBg);
  g.drawString("Cancel", x + w / 2, y + h / 2);
  g.drawString("Cancel", x + w / 2 + 1, y + h / 2);
  g.setTextDatum(lgfx::top_left);
}

// a button in its pressed look (lit up), for the instant after a touch
inline void pressed(int x, int y, int w, int h, const char* label, bool bold = true) {
  auto& g = M5.Display;
  g.fillRect(x, y, w, h, boot::kText);
  g.setTextDatum(lgfx::middle_center);
  g.setFont(&fonts::DejaVu24);
  g.setTextColor(boot::kBtnInk, boot::kText);
  g.drawString(label, x + w / 2, y + h / 2);
  if (bold) g.drawString(label, x + w / 2 + 1, y + h / 2);
  g.setTextDatum(lgfx::top_left);
}

inline void clear_lower_column() { M5.Display.fillRect(kColX, 430, kColW, 262, boot::kBg); }

// the camera picture: a sprite the frame is copied into, so the overlays go into it before the push
inline M5Canvas* pic = nullptr;
inline bool pic_make() {
  if (pic) return true;
  pic = new M5Canvas(&M5.Display);
  pic->setPsram(true);
  pic->setColorDepth(16);
  pic->setSwapBytes(false);
  return pic->createSprite(kPicW, kPicH) != nullptr;
}

// the grey frame, rotated 180 degrees (the sensor is upside down), brightened, into s.prev
inline void render(const uint8_t* src) {
  static uint8_t lut[256];
  static bool lut_done = false;
  if (!lut_done) {
    for (int i = 0; i < 256; ++i) lut[i] = uint8_t(255.0f * powf(i / 255.0f, 0.5f));   // the exposure follows the lit screen: lift the shadows
    lut_done = true;
  }
  for (int y = 0; y < kPicH; ++y) {
    const uint8_t* row = src + (size_t)(s.h - 1 - (y * s.h) / kPicH) * s.w;
    for (int x = 0; x < kPicW; ++x) {
      const uint8_t v = lut[row[s.w - 1 - (x * s.w) / kPicW]];
      const uint16_t c = uint16_t(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3));
      s.prev[y * kPicW + x] = uint16_t((c >> 8) | (c << 8));
    }
  }
}
inline void blit() { pic->pushImage(0, 0, kPicW, kPicH, s.prev); }
inline void present() { pic->pushSprite(&M5.Display, kPicX, kPicY); }

// a quarter as bright: what sits behind a result card
inline void dim() {
  for (int i = 0; i < kPicW * kPicH; ++i) {
    uint16_t c = uint16_t((s.prev[i] >> 8) | (s.prev[i] << 8));
    c = (c >> 1) & 0x7BEF;
    c = (c >> 1) & 0x7BEF;
    s.prev[i] = uint16_t((c >> 8) | (c << 8));
  }
}

// four corners round a box (the viewfinder, and the brackets on a code), into the sprite
inline void corners(int x0, int y0, int x1, int y1, int arm, int t, uint32_t color) {
  auto corner = [&](int cx, int cy, int dx, int dy) {
    pic->fillRect(dx > 0 ? cx : cx - arm, cy - (dy < 0 ? t - 1 : 0), arm + 1, t, color);
    pic->fillRect(cx - (dx < 0 ? t - 1 : 0), dy > 0 ? cy : cy - arm, t, arm + 1, color);
  };
  corner(x0, y0, +1, +1);
  corner(x1, y0, -1, +1);
  corner(x0, y1, +1, -1);
  corner(x1, y1, -1, -1);
}
inline void viewfinder() {
  const int cx = kPicW / 2, cy = kPicH / 2, h = 180;
  corners(cx - h, cy - h, cx + h, cy + h, 44, 5, boot::kText);
}
// brackets round the code, from its four corners in camera pixels
inline void brackets(const int* q, uint32_t color) {
  int x0 = 99999, y0 = 99999, x1 = -1, y1 = -1;
  for (int k = 0; k < 4; ++k) {
    const int px = (s.w - 1 - q[2 * k]) * kPicW / s.w, py = (s.h - 1 - q[2 * k + 1]) * kPicH / s.h;
    x0 = std::min(x0, px); x1 = std::max(x1, px); y0 = std::min(y0, py); y1 = std::max(y1, py);
  }
  const int m = 12;
  x0 = std::max(0, x0 - m); y0 = std::max(0, y0 - m); x1 = std::min(kPicW - 1, x1 + m); y1 = std::min(kPicH - 1, y1 + m);
  corners(x0, y0, x1, y1, std::max(20, std::min(x1 - x0, y1 - y0) / 4), 5, color);
}
// the bar along the foot of the picture: a hint, or "Code read"
inline void band(uint32_t color, const char* text) {
  const int y = kPicH - 70;
  pic->fillRect(0, y, kPicW, 70, boot::kBg);
  pic->fillRect(0, y, kPicW, 3, color);
  put_bold_on(*pic, 28, y + 22, text, &fonts::DejaVu24, color, boot::kBg);
}

// ---- the camera ------------------------------------------------------------------------------------------------------------------------
inline bool camera_start() {
  auto& io = M5.getIOExpander(0);   // pin 6 of the expander at 0x43 powers the camera (esp-bsp: BSP_CAMERA_EN)
  io.setDirection(6, true);
  io.digitalWrite(6, true);
  delay(100);
  const auto port = M5.In_I2C.getPort();
  M5.In_I2C.release();   // esp_video opens its own bus on the same pins; the touch panel and the clock are gone until the next start

  esp_video_init_csi_config_t csi = {};
  csi.sccb_config.init_sccb = true;
  csi.sccb_config.i2c_config.port = (uint8_t)port;
  csi.sccb_config.i2c_config.scl_pin = GPIO_NUM_32;
  csi.sccb_config.i2c_config.sda_pin = GPIO_NUM_31;
  csi.sccb_config.freq = 400000;
  csi.reset_pin = (gpio_num_t)-1;
  csi.pwdn_pin = (gpio_num_t)-1;
  esp_video_init_config_t cfg = {};
  cfg.csi = &csi;
  if (esp_video_init(&cfg) != ESP_OK) { Serial.println("[scan] esp_video_init failed"); return false; }
  s.fd = open(ESP_VIDEO_MIPI_CSI_DEVICE_NAME, O_RDONLY);
  if (s.fd < 0) { Serial.println("[scan] camera device did not open"); return false; }

  v4l2_format f = {};
  f.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  if (ioctl(s.fd, VIDIOC_G_FMT, &f) != 0) return false;
  if (f.fmt.pix.pixelformat != V4L2_PIX_FMT_RGB565) {   // the driver's default is RGB565; ask for it if not
    f.fmt.pix.pixelformat = V4L2_PIX_FMT_RGB565;
    if (ioctl(s.fd, VIDIOC_S_FMT, &f) != 0 || ioctl(s.fd, VIDIOC_G_FMT, &f) != 0 || f.fmt.pix.pixelformat != V4L2_PIX_FMT_RGB565) return false;
  }
  s.w = f.fmt.pix.width;
  s.h = f.fmt.pix.height;
  Serial.printf("[scan] camera %dx%d RGB565\n", s.w, s.h);

  v4l2_requestbuffers rb = {};
  rb.count = kBufs;
  rb.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  rb.memory = V4L2_MEMORY_MMAP;
  if (ioctl(s.fd, VIDIOC_REQBUFS, &rb) != 0) return false;
  for (int i = 0; i < kBufs; ++i) {
    v4l2_buffer b = {};
    b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    b.memory = V4L2_MEMORY_MMAP;
    b.index = i;
    if (ioctl(s.fd, VIDIOC_QUERYBUF, &b) != 0) return false;
    s.buf[i].len = b.length;
    s.buf[i].p = mmap(nullptr, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, s.fd, b.m.offset);
    if (s.buf[i].p == MAP_FAILED) { s.buf[i].p = nullptr; return false; }
    if (ioctl(s.fd, VIDIOC_QBUF, &b) != 0) return false;
  }
  int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  return ioctl(s.fd, VIDIOC_STREAMON, &type) == 0;
}

inline void camera_stop() {
  if (s.fd < 0) return;
  int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  ioctl(s.fd, VIDIOC_STREAMOFF, &type);
  for (auto& b : s.buf) if (b.p) { munmap(b.p, b.len); b.p = nullptr; }
  close(s.fd);
  s.fd = -1;
}

inline void free_frames() {
  for (void* p : {(void*)s.gray, (void*)s.snap, (void*)s.frozen}) if (p) heap_caps_free(p);   // s.prev stays: the result card is drawn over the last picture
  s.gray = s.snap = s.frozen = nullptr;
}

// ---- the decoder, on its own task ------------------------------------------------------------------------------------------------------
inline void decoder_task(void*) {
  ZXing::ReaderOptions opts;
  opts.setFormats(ZXing::BarcodeFormat::QRCode);
  opts.setTryHarder(true);
  opts.setTryRotate(true);
  s.stopped = false;
  while (!s.stop) {
    s.snap_taken = true;
    while (!s.snap_ready && !s.stop) vTaskDelay(pdMS_TO_TICKS(5));
    if (s.stop) break;
    s.snap_ready = false;
    ZXing::ImageView iv(s.snap, s.w, s.h, ZXing::ImageFormat::Lum);
    const auto res = ZXing::ReadBarcodes(iv, opts);
    ++s.decoded;
    if (!res.empty()) ++s.with_code;
    for (const auto& r : res) {
      if (!r.isValid() || s.found == 1) continue;
      std::string t = r.text();
      while (!t.empty() && (unsigned char)t.back() <= 0x20) t.pop_back();
      while (!t.empty() && (unsigned char)t.front() <= 0x20) t.erase(t.begin());
      const bool tok = hacore::looks_like_token(t);
      if (s.found == 2 && !tok && millis() - s.found_at < 1500) continue;   // the same wrong code again: leave the message be
      const auto& pos = r.position();
      for (int k = 0; k < 4; ++k) { s.quad[2 * k] = pos[k].x; s.quad[2 * k + 1] = pos[k].y; }
      if (tok) {
        memcpy(s.frozen, s.snap, (size_t)s.w * s.h);
        s.token = t;
        s.found_at = millis();
        s.found = 1;
        Serial.printf("[scan] token read, %u characters\n", (unsigned)t.size());
      } else {
        s.found_at = millis();
        s.found = 2;
        Serial.printf("[scan] a code that is not a token, %u characters\n", (unsigned)t.size());
      }
    }
  }
  s.stopped = true;
  vTaskDelete(nullptr);
}

}  // namespace d

enum class Icon { Spin, Check, X, Bang };

// The "get the token ready" screen. Touch still works here. true = start the camera, false = back (the caller restarts the panel).
inline bool intro() {
  using namespace boot;
  auto& g = M5.Display;
  g.fillScreen(kBg);
  d::hud_corners();
  d::put(72, 36, "NEW TOKEN  -  STEP 1 OF 2", &fonts::DejaVu18, kMuted);
  d::put(72, 70, "Get the token ready on your computer", &fonts::DejaVu40, kText);
  static const char* head[3] = {"Open your Home Assistant profile", "Create a long-lived token", "Leave the Token created window open"};
  static const char* sub[3] = {"Your name at the bottom left, then the Security tab.", "Name it Gundam Tab. Home Assistant shows it once.", "It shows the QR code the camera will read."};
  int y = 164;
  for (int i = 0; i < 3; ++i) {
    g.fillCircle(94, y + 22, 22, kCyan);
    char n[2] = {char('1' + i), 0};
    g.setTextDatum(lgfx::middle_center); g.setFont(&fonts::DejaVu24); g.setTextColor(kBtnInk, kCyan); g.drawString(n, 94, y + 22); g.setTextDatum(lgfx::top_left);
    d::put_bold(140, y, head[i], &fonts::DejaVu24, kText);
    int ty = y + 34;
    for (const std::string& l : wrap(sub[i], 1100, &fonts::DejaVu24)) { d::put(140, ty, l.c_str(), &fonts::DejaVu24, kDim); ty += 31; }
    y = ty + 28;
  }
  int ny = 480;
  for (const std::string& l : wrap("The touch screen stops while the camera is on. To stop scanning, touch it anywhere: the panel restarts.", 1100, &fonts::DejaVu24)) { d::put(72, ny, l.c_str(), &fonts::DejaVu24, kMuted); ny += 31; }
  struct Btn { int x, w; const char* label; bool primary; };
  const Btn btns[2] = {{72, 300, "Start camera", true}, {392, 200, "Back", false}};
  const int by = 598;
  for (const Btn& b : btns) {
    g.fillRect(b.x, by, b.w, kBtnH, b.primary ? kCyan : kCard);
    if (!b.primary) { g.drawRect(b.x, by, b.w, kBtnH, kBtnEdge); g.drawRect(b.x + 1, by + 1, b.w - 2, kBtnH - 2, kBtnEdge); }
    g.setTextDatum(lgfx::middle_center); g.setFont(&fonts::DejaVu24); g.setTextColor(b.primary ? kBtnInk : kBtnText, b.primary ? kCyan : kCard);
    g.drawString(b.label, b.x + b.w / 2, by + kBtnH / 2);
    if (b.primary) g.drawString(b.label, b.x + b.w / 2 + 1, by + kBtnH / 2);
    g.setTextDatum(lgfx::top_left);
  }
  const uint32_t t0 = millis();
  for (;;) {
    M5.update();
    const auto t = M5.Touch.getDetail();
    if (t.wasPressed() && t.y >= by && t.y < by + kBtnH) {
      for (const Btn& b : btns) if (t.x >= b.x && t.x < b.x + b.w) {
        d::pressed(b.x, by, b.w, kBtnH, b.label);
        delay(150);
        // wait for the finger to lift and read the controller until it is quiet: an unread report keeps its interrupt line low, and the cancel
        // check below needs the line high before the camera takes the bus
        uint32_t quiet = millis();
        while (millis() - quiet < 300) { M5.update(); if (M5.Touch.getDetail().isPressed()) quiet = millis(); delay(10); }
        return b.primary;
      }
    }
    if (millis() - t0 > 300000) return false;   // nobody there: back to the start-up card
    delay(20);
  }
}

// A result card over the dimmed picture, steps as in d::steps ("DDFT"), and, if `restart_ms` is not 0, a bar and a line that count down to the
// restart (this call blocks for that long). Icon::Spin returns at once: turn it with spin() while waiting.
inline void show(uint32_t color, Icon icon, const std::string& title, const std::string& body, const char* st, uint32_t restart_ms) {
  using namespace boot;
  auto& g = M5.Display;
  d::steps(st);
  d::clear_lower_column();
  const bool have_pic = d::s.prev && d::pic_make();
  if (!have_pic && d::pic_make()) d::pic->fillSprite(kBg);
  if (have_pic) { d::dim(); d::blit(); }
  if (!d::pic) return;
  auto& p = *d::pic;
  const int w = 760, tw = w - 154;
  const auto tl = wrap(title, tw, &fonts::DejaVu24);
  const auto bl = wrap(body, tw, &fonts::DejaVu24);
  const int h = std::max(130, 28 + (int)tl.size() * 31 + 6 + (int)bl.size() * 31 + 30 + (restart_ms ? 62 : 0));
  const int x = (kPicW - w) / 2, y = (kPicH - h) / 2 - 10;
  p.fillRect(x, y, w, h, kCard);
  p.drawRect(x, y, w, h, color);
  p.drawRect(x + 1, y + 1, w - 2, h - 2, color);
  const int ix = x + 30, iy = y + 30;   // the icon's box is 72 x 72
  if (icon == Icon::Spin) p.fillArc(ix + 36, iy + 36, 30, 37, 0, 360, kTrack);
  else {
    p.fillArc(ix + 36, iy + 36, 32, 36, 0, 360, color);
    if (icon == Icon::Check) d::glyph_check(p, ix + 36, iy + 38, 1.8f, color);
    else if (icon == Icon::X) d::glyph_x(p, ix + 36, iy + 36, 1.8f, color);
    else { p.fillRect(ix + 33, iy + 16, 7, 28, color); p.fillRect(ix + 33, iy + 51, 7, 7, color); }
  }
  int ty = y + 28;
  for (const std::string& l : tl) { d::put_bold_on(p, x + 124, ty, l.c_str(), &fonts::DejaVu24, color, kCard); ty += 31; }
  ty += 6;
  for (const std::string& l : bl) { d::put_on(p, x + 124, ty, l.c_str(), &fonts::DejaVu24, kText, kCard); ty += 31; }
  if (restart_ms) p.fillRect(x + 30, y + h - 62, w - 60, 8, kTrack);
  d::present();
  d::s.cx = kPicX + x; d::s.cy = kPicY + y; d::s.cw = w; d::s.ch = h;
  d::s.icon_x = kPicX + ix; d::s.icon_y = kPicY + iy;
  if (icon == Icon::Spin) { d::s.spun_at = 0; d::s.spin_t0 = millis(); return; }
  if (!restart_ms) return;
  const int bx = d::s.cx + 30, bw = w - 60, by = d::s.cy + h - 62;
  const uint32_t t0 = millis();
  int last_s = -1;
  for (uint32_t e = 0; e <= restart_ms; e = millis() - t0) {
    g.fillRect(bx, by, (int)((uint64_t)bw * e / restart_ms), 8, color);
    const int left = (int)((restart_ms - e + 999) / 1000);
    if (left != last_s) {
      last_s = left;
      char ln[40];
      snprintf(ln, sizeof ln, "The panel restarts in %d s", left);
      g.fillRect(bx, by + 18, bw, 31, kCard);
      d::put_on(g, bx, by + 18, ln, &fonts::DejaVu24, kMuted, kCard);
    }
    delay(60);
  }
}

// Turns the spinner of an Icon::Spin card; call it often (it moves every 90 ms). It stops after 5 s and keeps its last position (WCAG 2.2.2:
// movement that lasts longer than that needs a way to stop it); the card's words stay.
inline void spin() {
  auto& g = M5.Display;
  const uint32_t now = millis();
  if (now - d::s.spun_at < 90 || now - d::s.spin_t0 > 5000) return;
  d::s.spun_at = now;
  const int cx = d::s.icon_x + 36, cy = d::s.icon_y + 36;
  const float a = float((now / 4) % 360);
  g.fillArc(cx, cy, 30, 37, 0, 360, boot::kTrack);
  const float a1 = a + 100.0f;
  if (a1 <= 360.0f) g.fillArc(cx, cy, 30, 37, a, a1, boot::kCyan);
  else { g.fillArc(cx, cy, 30, 37, a, 360, boot::kCyan); g.fillArc(cx, cy, 30, 37, 0, a1 - 360.0f, boot::kCyan); }
}

// Runs the scan screen. On Outcome::Token, `token` holds the text and the screen shows the frozen picture with "Code read"; the caller goes on with
// show(). The touch panel is gone afterwards: the caller restarts the panel in every case.
inline Outcome run(std::string& token, uint32_t timeout_ms = 45000) {
  using namespace boot;
  auto& g = M5.Display;
  g.fillScreen(kBg);
  d::hud_corners();
  d::header();
  g.drawRect(kPicX - 2, kPicY - 2, kPicW + 4, kPicH + 4, kEdge);
  d::steps("ATTT");
  d::ring(timeout_ms / 1000, timeout_ms / 1000);
  d::cancel_box(true);

  const bool ok = d::camera_start() && d::pic_make();
  if (!ok) { d::camera_stop(); return Outcome::NoCamera; }
  const size_t n = (size_t)d::s.w * d::s.h;
  d::s.gray = (uint8_t*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
  d::s.snap = (uint8_t*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
  d::s.frozen = (uint8_t*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
  d::s.prev = (uint16_t*)heap_caps_malloc((size_t)kPicW * kPicH * 2, MALLOC_CAP_SPIRAM);
  if (!d::s.gray || !d::s.snap || !d::s.frozen || !d::s.prev) { d::camera_stop(); d::free_frames(); return Outcome::NoCamera; }
  d::s.found = 0;
  d::s.snap_ready = false;
  d::s.snap_taken = true;
  d::s.stop = false;
  d::s.stopped = false;   // set here, not by the task: the wind-down below waits for it
  xTaskCreatePinnedToCore(d::decoder_task, "scan", 32768, nullptr, 2, &d::s.task, 0);

  const uint32_t t0 = millis();
  uint32_t armed_at = 0;           // when the interrupt pin first stayed high (the touch that opened this screen has let go)
  uint32_t shown_other_at = 0;     // when "not a token" was put up
  uint32_t last_left = 99999, frames = 0, last_log = 0;
  Outcome out = Outcome::TimedOut;
  for (;;) {
    const uint32_t now = millis();
    // cancel: any touch pulls the controller's interrupt pin low; the pin has to have rested high for 0.6 s first
    if (gpio_get_level((gpio_num_t)kCancelPin)) {
      if (!armed_at) armed_at = now;
    } else {
      if (armed_at && now - armed_at > 600) { d::pressed(kColX, 618, kColW, 72, "Cancel"); delay(150); out = Outcome::Cancelled; break; }
      armed_at = 0;   // low too soon (the touch that opened this screen letting go): start the rest again
    }
    if (now - t0 >= timeout_ms) { out = Outcome::TimedOut; break; }

    v4l2_buffer b = {};
    b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    b.memory = V4L2_MEMORY_MMAP;
    if (ioctl(d::s.fd, VIDIOC_DQBUF, &b) != 0) { delay(5); continue; }
    const uint16_t* f = (const uint16_t*)d::s.buf[b.index].p;
    for (size_t i = 0; i < n; ++i) d::s.gray[i] = uint8_t(((f[i] >> 5) & 63) << 2);   // green: 6 bits, a fine grey for a decoder
    ioctl(d::s.fd, VIDIOC_QBUF, &b);
    if (d::s.snap_taken && !d::s.snap_ready) {
      memcpy(d::s.snap, d::s.gray, n);
      d::s.snap_taken = false;
      d::s.snap_ready = true;
    }

    if (d::s.found == 1) {   // a token: show the frame it was read from, with brackets and "Code read"
      d::render(d::s.frozen);
      d::blit();
      d::brackets(d::s.quad, kOk);
      d::band(kOk, "Code read");
      d::present();
      d::steps("DDTT");
      d::clear_lower_column();
      token = d::s.token;
      delay(kFreezeMs);
      out = Outcome::Token;
      break;
    }
    d::render(d::s.gray);
    d::blit();
    if (d::s.found == 2 && !shown_other_at) shown_other_at = now;
    else if (shown_other_at && now - shown_other_at > 4000 && now - d::s.found_at > 1500) { shown_other_at = 0; d::s.found = 0; }
    if (shown_other_at) {
      d::brackets(d::s.quad, kWarn);
      d::band(kWarn, "That code isn't a token. Show the token's QR code and try again.");
    } else {
      d::viewfinder();
    }
    d::present();
    ++frames;
    if (now - last_log >= 3000) {
      uint32_t sum = 0;
      for (size_t i = 0; i < n; i += 997) sum += d::s.gray[i];
      Serial.printf("[scan] %lu frames, %lu decoded, %lu with a code, mean %lu, touch pin %d\n", (unsigned long)frames, (unsigned long)d::s.decoded, (unsigned long)d::s.with_code, (unsigned long)(sum / (n / 997 + 1)), gpio_get_level((gpio_num_t)kCancelPin));
      last_log = now;
    }
    const uint32_t left = (timeout_ms - std::min(timeout_ms, now - t0) + 999) / 1000;
    if (left != last_left) { last_left = left; d::ring(left, timeout_ms / 1000); }
  }

  // wind the camera and the decoder down; the picture stays in d::s.prev for the result card
  d::s.stop = true;
  for (int i = 0; i < 300 && !d::s.stopped; ++i) delay(10);
  d::camera_stop();
  d::free_frames();
  if (out == Outcome::Cancelled) Serial.println("[scan] cancelled by a touch");
  if (out == Outcome::TimedOut) Serial.println("[scan] nothing read in time");
  return out;
}

}  // namespace scan
}  // namespace live
