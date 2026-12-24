// M3g spike: can the Tab5 front camera read the QR code Home Assistant shows for a new token? Not part of the product.
//   pio run -e camtest -t upload
// It powers the camera, starts esp_video (MIPI-CSI + ISP, SC202CS, 1280x720), shows a live grey preview (rotated 180
// degrees: the sensor is mounted upside down) and decodes it with ZXing-cpp on a second task. On a read the picture
// freezes on the decoded frame for 4 s with brackets round the code. Counters sit right of the picture.
// Serial lines start with "CAM ": fmt (what the driver offers), fps (every 2 s), seen (a code came into view),
// qr (a read: length and a checksum, never the content), miss (a code was found but could not be read).
// Serial 'd' / 'h' dumps the last grey frame (full / half size) as hex rows. Findings: docs/design/07-provisioning.md section 9.
#include <Arduino.h>
#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <esp_video_init.h>
#include <esp_video_device.h>
#include <linux/videodev2.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "ReadBarcode.h"

namespace {

constexpr int kCamEnablePin = 6;  // PI4IOE5V6408 at 0x43, pin 6 (esp-bsp: BSP_CAMERA_EN)
constexpr int kPrevW = 960, kPrevH = 540;
constexpr int kNumBufs = 2;  // a short queue: frames older than one behind the camera only add lag

struct Buf {
  void* p = nullptr;
  size_t len = 0;
};
Buf g_buf[kNumBufs];
int g_fd = -1;
uint32_t g_fmt = 0;
int g_w = 0, g_h = 0, g_stride = 0;
uint8_t* g_gray = nullptr;  // w*h, luminance of the last frame
uint16_t* g_prev = nullptr;  // preview, half size

const char* fourcc(uint32_t f) {
  static char s[5];
  for (int i = 0; i < 4; ++i) s[i] = char((f >> (8 * i)) & 0xff);
  s[4] = 0;
  return s;
}

void say(const char* msg, uint32_t colour = TFT_WHITE) {
  M5.Display.fillRect(0, 0, 1280, 40, TFT_BLACK);
  M5.Display.setTextColor(colour, TFT_BLACK);
  M5.Display.setTextSize(2);
  M5.Display.setCursor(10, 8);
  M5.Display.print(msg);
  Serial.printf("CAM %s\n", msg);
}

[[noreturn]] void halt(const char* why) {
  say(why, TFT_RED);
  for (;;) delay(1000);
}

bool power_camera() {
  auto& io = M5.getIOExpander(0);
  bool ok = io.setDirection(kCamEnablePin, true);
  ok = io.digitalWrite(kCamEnablePin, true) && ok;
  delay(100);
  return ok;
}

// luminance of a whole frame, converted outside the pixel loop (a per-pixel switch ran at 5 fps)
void to_gray(const uint8_t* f, uint8_t* dst) {
  const int n = g_w * g_h;
  switch (g_fmt) {
    case V4L2_PIX_FMT_YUV420:  // Y plane first, nothing to convert
    case V4L2_PIX_FMT_GREY:
      memcpy(dst, f, n);
      break;
    case V4L2_PIX_FMT_UYVY:
      for (int i = 0; i < n; ++i) dst[i] = f[i * 2 + 1];
      break;
    case V4L2_PIX_FMT_RGB565:  // green channel only: 6 bits, and 4x faster than a weighted sum
      for (int i = 0; i < n; ++i) dst[i] = uint8_t(((((const uint16_t*)f)[i] >> 5) & 63) << 2);
      break;
    default:  // raw Bayer: good enough for a first look
      memcpy(dst, f, n);
  }
}

bool start_camera() {
  if (!power_camera()) say("expander write failed (continuing)", TFT_YELLOW);

  // M5Unified owns the shared internal I2C bus (touch, clock, expanders). The camera driver wants it for its own
  // sensor bus, so hand it over for the duration of the spike.
  auto port = M5.In_I2C.getPort();
  M5.In_I2C.release();

  esp_video_init_csi_config_t csi = {};
  csi.sccb_config.init_sccb = true;
  csi.sccb_config.i2c_config.port = (uint8_t)port;
  csi.sccb_config.i2c_config.scl_pin = GPIO_NUM_32;
  csi.sccb_config.i2c_config.sda_pin = GPIO_NUM_31;
  csi.sccb_config.freq = 400000;
  csi.reset_pin = (gpio_num_t)-1;
  csi.pwdn_pin = (gpio_num_t)-1;
  csi.dont_init_ldo = false;
  esp_video_init_config_t cfg = {};
  cfg.csi = &csi;
  esp_err_t e = esp_video_init(&cfg);
  if (e != ESP_OK) {
    char m[80];
    snprintf(m, sizeof m, "esp_video_init failed 0x%x", (unsigned)e);
    say(m, TFT_RED);
    return false;
  }

  g_fd = open(ESP_VIDEO_MIPI_CSI_DEVICE_NAME, O_RDONLY);
  if (g_fd < 0) {
    say("open /dev/video0 failed", TFT_RED);
    return false;
  }

  v4l2_capability cap = {};
  if (ioctl(g_fd, VIDIOC_QUERYCAP, &cap) == 0)
    Serial.printf("CAM caps driver=%s card=%s\n", (const char*)cap.driver, (const char*)cap.card);

  // what the driver offers
  uint32_t pick = 0;
  for (int i = 0;; ++i) {
    v4l2_fmtdesc d = {};
    d.index = i;
    d.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(g_fd, VIDIOC_ENUM_FMT, &d) != 0) break;
    Serial.printf("CAM fmt offered %s (%s)\n", fourcc(d.pixelformat), (const char*)d.description);
    if (d.pixelformat == V4L2_PIX_FMT_RGB565 || d.pixelformat == V4L2_PIX_FMT_GREY) pick = d.pixelformat;
  }

#ifdef CAM_PICK  // try one format by name: -DCAM_PICK=V4L2_PIX_FMT_RGB565
  pick = CAM_PICK;
#endif
  v4l2_format f = {};
  f.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  if (ioctl(g_fd, VIDIOC_G_FMT, &f) != 0) {
    say("G_FMT failed", TFT_RED);
    return false;
  }
  Serial.printf("CAM fmt default %s %ux%u\n", fourcc(f.fmt.pix.pixelformat), (unsigned)f.fmt.pix.width,
                (unsigned)f.fmt.pix.height);
  if (pick) {
    f.fmt.pix.pixelformat = pick;
    if (ioctl(g_fd, VIDIOC_S_FMT, &f) != 0) Serial.println("CAM fmt S_FMT refused, keeping default");
    ioctl(g_fd, VIDIOC_G_FMT, &f);
  }
  g_fmt = f.fmt.pix.pixelformat;
  g_w = f.fmt.pix.width;
  g_h = f.fmt.pix.height;
  g_stride = g_w * (g_fmt == V4L2_PIX_FMT_RGB565 || g_fmt == V4L2_PIX_FMT_UYVY ? 2 : 1);
  Serial.printf("CAM fmt chosen %s %dx%d stride %d size %u\n", fourcc(g_fmt), g_w, g_h, g_stride,
                (unsigned)f.fmt.pix.sizeimage);

  v4l2_requestbuffers rb = {};
  rb.count = kNumBufs;
  rb.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  rb.memory = V4L2_MEMORY_MMAP;
  if (ioctl(g_fd, VIDIOC_REQBUFS, &rb) != 0) {
    say("REQBUFS failed", TFT_RED);
    return false;
  }
  for (int i = 0; i < kNumBufs; ++i) {
    v4l2_buffer b = {};
    b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    b.memory = V4L2_MEMORY_MMAP;
    b.index = i;
    if (ioctl(g_fd, VIDIOC_QUERYBUF, &b) != 0) {
      say("QUERYBUF failed", TFT_RED);
      return false;
    }
    g_buf[i].len = b.length;
    g_buf[i].p = mmap(nullptr, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, g_fd, b.m.offset);
    if (g_buf[i].p == MAP_FAILED) {
      say("mmap failed", TFT_RED);
      return false;
    }
    if (ioctl(g_fd, VIDIOC_QBUF, &b) != 0) {
      say("QBUF failed", TFT_RED);
      return false;
    }
  }
  int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  if (ioctl(g_fd, VIDIOC_STREAMON, &type) != 0) {
    say("STREAMON failed", TFT_RED);
    return false;
  }
  return true;
}

uint32_t checksum(const uint8_t* d, int n) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < n; ++i) h = (h ^ d[i]) * 16777619u;
  return h;
}

// the grey frame, rotated 180 degrees (the sensor is mounted upside down), brightened, at kPrevW x kPrevH
void render_preview(const uint8_t* src) {
  static uint8_t lut[256];
  static bool lut_done = false;
  if (!lut_done) {
    for (int i = 0; i < 256; ++i) lut[i] = uint8_t(255.0f * powf(i / 255.0f, 0.5f));  // brighten the shadows
    lut_done = true;
  }
  for (int y = 0; y < kPrevH; ++y) {
    const uint8_t* row = src + (size_t)(g_h - 1 - (y * g_h) / kPrevH) * g_w;
    for (int x = 0; x < kPrevW; ++x) {
      uint8_t v = lut[row[g_w - 1 - (x * g_w) / kPrevW]];
      uint16_t c = uint16_t(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3));
      g_prev[y * kPrevW + x] = uint16_t((c >> 8) | (c << 8));
    }
  }
  M5.Display.setSwapBytes(false);
  M5.Display.pushImage(0, 48, kPrevW, kPrevH, g_prev);
}

uint8_t* g_snap = nullptr;          // grey frame handed to the decoder
volatile bool g_snap_ready = false;  // loop() -> decoder: a new frame is in g_snap
volatile bool g_snap_taken = true;   // decoder -> loop(): it wants the next one
volatile int g_cands = 0;            // capstone groups seen in the last decoded frame
volatile uint32_t g_reads = 0;       // successful decodes so far
volatile uint32_t g_decoded_frames = 0;
volatile uint32_t g_dec_ms = 0;
volatile uint32_t g_captured = 0;      // camera frames received
volatile uint32_t g_with_code = 0;     // decoded frames in which a code was found
volatile uint32_t g_invalid = 0;       // a code was found but could not be read
volatile uint32_t g_last_read_ms = 0;  // millis() of the last good read
uint8_t* g_frozen = nullptr;           // the exact grey frame a code was read from
volatile uint32_t g_freeze_until = 0;  // millis() until which the picture stays frozen
volatile bool g_hit = false;           // decoder -> loop(): g_frozen and g_quad hold a fresh read
int g_quad[8];                         // the code's four corners in camera pixels (x0,y0 .. x3,y3)

// ZXing-cpp, QR only. It runs on its own task (core 0) so the preview keeps the camera's pace.
void decoder_task(void*) {
  ZXing::ReaderOptions opts;
  opts.setFormats(ZXing::BarcodeFormat::QRCode);
  opts.setTryHarder(true);
  opts.setTryRotate(true);
  Serial.printf("CAM zxing ready for %dx%d\n", g_w, g_h);
  int last_n = 0;
  for (;;) {
    g_snap_taken = true;
    while (!g_snap_ready) vTaskDelay(pdMS_TO_TICKS(5));
    g_snap_ready = false;
    uint32_t d0 = millis();
    ZXing::ImageView iv(g_snap, g_w, g_h, ZXing::ImageFormat::Lum);
    auto res = ZXing::ReadBarcodes(iv, opts);
    int n = (int)res.size();
    g_cands = n;
    if (n > 0) ++g_with_code;
    if (n > 0 && last_n == 0) Serial.printf("CAM seen t=%lu candidates=%d\n", (unsigned long)millis(), n);
    last_n = n;
    for (auto& r : res) {
      if (r.isValid()) {
        ++g_reads;
        g_last_read_ms = millis();
        if (!g_hit && millis() >= g_freeze_until) {  // first read of a hold: keep the frame and where the code is
          const auto& pos = r.position();
          for (int k = 0; k < 4; ++k) {
            g_quad[2 * k] = pos[k].x;
            g_quad[2 * k + 1] = pos[k].y;
          }
          memcpy(g_frozen, g_snap, (size_t)g_w * g_h);
          g_hit = true;
        }
        std::string t = r.text();
        Serial.printf("CAM qr t=%lu len=%d fnv=%08x\n", (unsigned long)millis(), (int)t.size(),
                      (unsigned)checksum((const uint8_t*)t.data(), (int)t.size()));
      } else {
        ++g_invalid;
        Serial.printf("CAM miss t=%lu code seen, not valid\n", (unsigned long)millis());
      }
    }
    g_dec_ms += millis() - d0;
    ++g_decoded_frames;
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);  // never block on a full USB buffer when nobody is reading: the picture must not freeze
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(1);
  M5.Display.fillScreen(TFT_BLACK);
  M5.Display.setBrightness(200);
  Serial.printf("\nCAM spike start, display %dx%d\n", (int)M5.Display.width(), (int)M5.Display.height());
  say("camera spike: starting");

  if (!start_camera()) halt("camera did not start (see serial)");

  g_gray = (uint8_t*)heap_caps_malloc((size_t)g_w * g_h, MALLOC_CAP_SPIRAM);
  g_snap = (uint8_t*)heap_caps_malloc((size_t)g_w * g_h, MALLOC_CAP_SPIRAM);
  g_frozen = (uint8_t*)heap_caps_malloc((size_t)g_w * g_h, MALLOC_CAP_SPIRAM);
  g_prev = (uint16_t*)heap_caps_malloc((size_t)kPrevW * kPrevH * 2, MALLOC_CAP_SPIRAM);
  if (!g_gray || !g_snap || !g_frozen || !g_prev) halt("no memory for frames");
  xTaskCreatePinnedToCore(decoder_task, "qr", 32768, nullptr, 2, nullptr, 0);
  say("streaming");
}

void loop() {
  static uint32_t frames = 0, t0 = millis(), conv_ms = 0, status_ms = 0;

  v4l2_buffer b = {};
  b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  b.memory = V4L2_MEMORY_MMAP;
  if (ioctl(g_fd, VIDIOC_DQBUF, &b) != 0) {
    delay(5);
    return;
  }
  ++g_captured;
  uint32_t c0 = millis();
  to_gray((const uint8_t*)g_buf[b.index].p, g_gray);
  ioctl(g_fd, VIDIOC_QBUF, &b);
  uint64_t sum = 0;
  for (int i = 0; i < g_w * g_h; i += 16) sum += g_gray[i];
  sum *= 16;
  conv_ms += millis() - c0;

  if (g_snap_taken && !g_snap_ready) {  // give the decoder the newest frame whenever it is free
    memcpy(g_snap, g_gray, (size_t)g_w * g_h);
    g_snap_taken = false;
    g_snap_ready = true;
  }

  uint32_t tnow2 = millis();
  if (g_hit) {  // a code was read: show that very frame with brackets round the code, for 4 s
    render_preview(g_frozen);
    // corners in preview pixels (the preview is rotated 180 degrees and scaled to kPrevW x kPrevH)
    int x0 = 99999, y0 = 99999, x1 = -1, y1 = -1;
    for (int k = 0; k < 4; ++k) {
      int px = (g_w - 1 - g_quad[2 * k]) * kPrevW / g_w, py = (g_h - 1 - g_quad[2 * k + 1]) * kPrevH / g_h;
      x0 = px < x0 ? px : x0;
      x1 = px > x1 ? px : x1;
      y0 = py < y0 ? py : y0;
      y1 = py > y1 ? py : y1;
    }
    const int m = 12;  // breathing room round the code
    x0 -= m; y0 -= m; x1 += m; y1 += m;
    const int arm = ((x1 - x0) < (y1 - y0) ? (x1 - x0) : (y1 - y0)) / 4, t = 5;
    auto bracket = [&](int cx, int cy, int dx, int dy) {  // an L-shaped corner pointing into the box
      int ax = cx + dx * arm, ay = cy + dy * arm;
      M5.Display.fillRect(dx > 0 ? cx : ax, cy - (dy < 0 ? t - 1 : 0), arm + 1, t, TFT_GREEN);
      M5.Display.fillRect(cx - (dx < 0 ? t - 1 : 0), dy > 0 ? cy : ay, t, arm + 1, TFT_GREEN);
    };
    const int oy = 48;  // the preview sits 48 px down
    bracket(x0, y0 + oy, +1, +1);
    bracket(x1, y0 + oy, -1, +1);
    bracket(x0, y1 + oy, +1, -1);
    bracket(x1, y1 + oy, -1, -1);
    M5.Display.setTextSize(3);
    M5.Display.setTextColor(TFT_GREEN, TFT_BLACK);
    M5.Display.setCursor(12, 48 + kPrevH + 12);
    M5.Display.print("READ OK - frozen");
    g_freeze_until = tnow2 + 4000;
    g_hit = false;
  } else if (tnow2 >= g_freeze_until) {
    if (g_freeze_until) {  // thaw: clear the caption
      M5.Display.fillRect(0, 48 + kPrevH, 960, 60, TFT_BLACK);
      g_freeze_until = 0;
    }
    render_preview(g_gray);
  }

  uint32_t now = millis();
  if (now - status_ms > 400) {  // counters, right of the picture
    status_ms = now;
    uint32_t reads = g_reads, withc = g_with_code, att = g_decoded_frames, inv = g_invalid;
    char l[7][40];
    snprintf(l[0], 40, "Captured     %lu", (unsigned long)g_captured);
    snprintf(l[1], 40, "Decoded      %lu", (unsigned long)att);
    snprintf(l[2], 40, "Code found   %lu", (unsigned long)withc);
    snprintf(l[3], 40, "Read OK      %lu", (unsigned long)reads);
    snprintf(l[4], 40, "Not readable %lu", (unsigned long)inv);
    snprintf(l[5], 40, "Read rate    %lu%%", (unsigned long)(withc ? reads * 100 / withc : 0));
    if (g_last_read_ms) snprintf(l[6], 40, "Last read    %lus ago", (unsigned long)((now - g_last_read_ms) / 1000));
    else snprintf(l[6], 40, "Last read    -");
    M5.Display.fillRect(970, 48, 310, 330, TFT_BLACK);
    M5.Display.setTextSize(2);
    for (int i = 0; i < 7; ++i) {
      M5.Display.setTextColor(i == 3 ? (reads ? TFT_GREEN : TFT_WHITE) : (i == 4 && inv ? TFT_YELLOW : TFT_WHITE), TFT_BLACK);
      M5.Display.setCursor(976, 56 + i * 36);
      M5.Display.print(l[i]);
    }
    M5.Display.setTextColor(0x8410, TFT_BLACK);
    M5.Display.setCursor(976, 56 + 7 * 36 + 10);
    M5.Display.printf("decode %lu ms", (unsigned long)(att ? g_dec_ms / att : 0));
    char m[64];
    snprintf(m, sizeof m, "camera spike   %s", g_reads ? "reading" : "looking for a code");
    say(m, g_reads ? TFT_GREEN : TFT_WHITE);
  }

  if (Serial.available()) {
    int ch = Serial.read();
    if (ch == 'd' || ch == 'h') {  // dump the last frame: 'd' full size, 'h' half size; CAMDUMP w h, then one hex line per row
      int st = ch == 'd' ? 1 : 2, w = g_w / st, h = g_h / st;
      Serial.printf("CAMDUMP %d %d reads=%lu\n", w, h, (unsigned long)g_reads);
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) Serial.printf("%02x", g_gray[(size_t)(y * st) * g_w + x * st]);
        Serial.print('\n');
      }
      Serial.println("CAMDUMP end");
    }
  }

  ++frames;
  if (now - t0 >= 2000) {
    Serial.printf("CAM fps %.1f mean %u convert %lu ms decoded %lu reads %lu\n", frames * 1000.0 / (now - t0),
                  (unsigned)(sum / ((uint64_t)g_w * g_h)), frames ? (unsigned long)(conv_ms / frames) : 0UL,
                  (unsigned long)g_decoded_frames, (unsigned long)g_reads);
    conv_ms = 0;
    frames = 0;
    t0 = now;
  }
}
