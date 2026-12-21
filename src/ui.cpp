#include "ui.h"

#include <M5Unified.h>
#include <WiFi.h>

#include <functional>
#include <vector>

#include "config.h"
#include "ha.h"

namespace {

enum Page { PAGE_LIGHTS, PAGE_SCENES, PAGE_HOME, N_PAGES };
const char* PAGE_NAMES[N_PAGES] = {"Lights", "Scenes", "Home"};

constexpr int W = 1280, H = 720;
constexpr int HEADER_H = 84, TABBAR_H = 88, PAD = 16;

M5Canvas canvas(&M5.Display);

struct Btn {
  int x, y, w, h;
  std::function<void()> fn;
};
std::vector<Btn> btns;

Page page = PAGE_LIGHTS;
bool dirty = true;
uint32_t lastVersion = 0, lastMinute = 0xFFFFFFFF;

uint16_t col(uint8_t r, uint8_t g, uint8_t b) { return canvas.color565(r, g, b); }

struct Palette {
  uint16_t bg, tile, tileOn, accent, text, dim, warn, ok;
} P;

void drawText(const char* s, int x, int y, const lgfx::IFont* f, uint16_t c,
              textdatum_t d = top_left) {
  canvas.setFont(f);
  canvas.setTextColor(c);
  canvas.setTextDatum(d);
  canvas.drawString(s, x, y);
}

void tile(int x, int y, int w, int h, bool on, const char* title, const char* sub,
          std::function<void()> fn = nullptr) {
  canvas.fillRoundRect(x, y, w, h, 18, on ? P.tileOn : P.tile);
  if (on) canvas.fillRoundRect(x, y, 10, h, 5, P.accent);
  drawText(title, x + 32, y + 24, &fonts::DejaVu40, P.text);
  drawText(sub, x + 32, y + 24 + 64, &fonts::DejaVu24, on ? P.text : P.dim);
  if (fn) btns.push_back({x, y, w, h, fn});
}

bool isOn(const Entity& e) {
  return e.state == "on" || e.state == "playing" || e.state == "cleaning" ||
         e.state == "heat" || e.state == "open";
}

String cap(String s) {
  s.replace('_', ' ');
  if (s.length()) s.setCharAt(0, toupper(s[0]));
  return s;
}

void drawHeader() {
  struct tm t;
  char buf[48];
  if (getLocalTime(&t, 0)) {
    strftime(buf, sizeof(buf), "%-I:%M %p", &t);
    drawText(buf, PAD + 8, 8, &fonts::DejaVu56, P.text);
    strftime(buf, sizeof(buf), "%a %b %-d", &t);
    drawText(buf, 360, 40, &fonts::DejaVu24, P.dim);
  } else {
    drawText("--:--", PAD + 8, 8, &fonts::DejaVu56, P.dim);
  }

  Entity w = ha::get(E_WEATHER);
  if (w.known) {
    snprintf(buf, sizeof(buf), "%.0f\xC2\xB0""F  %s", w.temp, cap(w.state).c_str());
    drawText(buf, 620, 26, &fonts::DejaVu40, P.text);
  }

  // Status chips on the right: person, doors, link.
  Entity person = ha::get(E_PERSON);
  Entity fd = ha::get(E_FRONT_DOOR), pd = ha::get(E_PATIO_DOOR);
  bool anyOpen = isOn(fd) || isOn(pd);
  const char* doors = anyOpen ? "Door open" : "Doors closed";
  drawText(doors, W - 330, 14, &fonts::DejaVu18, anyOpen ? P.warn : P.dim, top_right);
  drawText(person.known ? cap(person.state).c_str() : "?", W - 330, 44,
           &fonts::DejaVu18, P.dim, top_right);
  bool linked = WiFi.status() == WL_CONNECTED && ha::online();
  const char* link = WiFi.status() != WL_CONNECTED ? "Wi-Fi down"
                     : ha::online()                ? "HA online"
                                                   : "HA unreachable";
  drawText(link, W - PAD - 8, 26, &fonts::DejaVu24, linked ? P.ok : P.warn, top_right);
}

void drawTabBar() {
  int y = H - TABBAR_H;
  canvas.fillRect(0, y, W, TABBAR_H, P.tile);
  int tw = W / N_PAGES;
  for (int i = 0; i < N_PAGES; i++) {
    bool sel = (page == i);
    if (sel) canvas.fillRect(i * tw, y, tw, 6, P.accent);
    drawText(PAGE_NAMES[i], i * tw + tw / 2, y + TABBAR_H / 2 + 3, &fonts::DejaVu40,
             sel ? P.text : P.dim, middle_center);
    btns.push_back({i * tw, y, tw, TABBAR_H, [i]() { page = (Page)i; dirty = true; }});
  }
}

void drawLights() {
  int top = HEADER_H + PAD, bottom = H - TABBAR_H - PAD;
  int cols = 3, rows = 2;
  int tw = (W - PAD * (cols + 1)) / cols, th = (bottom - top - PAD * (rows - 1)) / rows;
  for (int i = 0; i < N_ROOMS; i++) {
    int x = PAD + (i % cols) * (tw + PAD), y = top + (i / cols) * (th + PAD);
    String id = String("light.") + ROOMS[i].slug + "_" + ROOMS[i].slug;
    Entity e = ha::get(id.c_str());
    const char* sub = !e.known ? "not found" : e.state == "unavailable" ? "unavailable"
                                              : e.state == "on"          ? "On" : "Off";
    tile(x, y, tw, th, e.state == "on", ROOMS[i].name, sub,
         e.known ? std::function<void()>([id]() { ha::call("light", "toggle", id.c_str()); })
                 : nullptr);
  }
}

void drawScenes() {
  int top = HEADER_H + PAD, bottom = H - TABBAR_H - PAD;
  int rowH = (bottom - top - PAD * (N_ROOMS - 1)) / N_ROOMS;
  int labelW = 230;
  int bw = (W - PAD * 2 - labelW - PAD * (N_SCENES - 1)) / N_SCENES;
  for (int r = 0; r < N_ROOMS; r++) {
    int y = top + r * (rowH + PAD);
    drawText(ROOMS[r].name, PAD + 8, y + rowH / 2, &fonts::DejaVu24, P.text, middle_left);
    for (int s = 0; s < N_SCENES; s++) {
      int x = PAD + labelW + s * (bw + PAD);
      String id = String("scene.") + ROOMS[r].slug + "_" + ROOMS[r].slug + "_" + SCENES[s].suffix;
      bool exists = ha::get(id.c_str()).known;
      canvas.fillRoundRect(x, y, bw, rowH, 14, exists ? P.tile : P.bg);
      drawText(SCENES[s].label, x + bw / 2, y + rowH / 2, &fonts::DejaVu18,
               exists ? P.text : P.dim, middle_center);
      if (exists)
        btns.push_back({x, y, bw, rowH, [id]() { ha::call("scene", "turn_on", id.c_str()); }});
    }
  }
}

void drawHome() {
  int top = HEADER_H + PAD, bottom = H - TABBAR_H - PAD;
  int cols = 3, rows = 2;
  int tw = (W - PAD * (cols + 1)) / cols, th = (bottom - top - PAD * (rows - 1)) / rows;
  auto pos = [&](int i, int& x, int& y) {
    x = PAD + (i % cols) * (tw + PAD);
    y = top + (i / cols) * (th + PAD);
  };
  int x, y;
  char sub[96];

  Entity vac = ha::get(E_VACUUM);
  pos(0, x, y);
  bool docked = vac.state == "docked" || vac.state == "idle";
  tile(x, y, tw, th, vac.state == "cleaning", "Vacuum",
       vac.known ? cap(vac.state).c_str() : "not found",
       !vac.known ? nullptr : std::function<void()>([docked]() {
         ha::call("vacuum", docked ? "start" : "return_to_base", E_VACUUM);
       }));

  Entity fan = ha::get(E_PURIFIER), pm = ha::get(E_PM25);
  pos(1, x, y);
  snprintf(sub, sizeof(sub), "%s  PM2.5 %s", fan.state == "on" ? "On" : "Off",
           pm.known ? pm.state.c_str() : "?");
  tile(x, y, tw, th, fan.state == "on", "Air purifier", sub,
       fan.known ? std::function<void()>([]() { ha::call("fan", "toggle", E_PURIFIER); }) : nullptr);

  Entity hum = ha::get(E_HUMIDIFIER);
  pos(2, x, y);
  tile(x, y, tw, th, hum.state == "on", "Humidifier", hum.known ? cap(hum.state).c_str() : "not found",
       hum.known ? std::function<void()>([]() { ha::call("humidifier", "toggle", E_HUMIDIFIER); })
                 : nullptr);

  Entity media = ha::get(E_MEDIA);
  pos(3, x, y);
  String title = media.title.length() ? media.title : cap(media.state);
  if (title.length() > 28) title = title.substring(0, 27) + "...";
  tile(x, y, tw, th, media.state == "playing", "Soundwave", title.c_str(),
       media.known ? std::function<void()>([]() { ha::call("media_player", "media_play_pause", E_MEDIA); })
                   : nullptr);

  Entity fd = ha::get(E_FRONT_DOOR), pd = ha::get(E_PATIO_DOOR);
  pos(4, x, y);
  snprintf(sub, sizeof(sub), "Front %s  Patio %s", isOn(fd) ? "open" : "closed",
           isOn(pd) ? "open" : "closed");
  tile(x, y, tw, th, isOn(fd) || isOn(pd), "Doors", sub);

  Entity t = ha::get(E_ROOM_TEMP), h = ha::get(E_ROOM_HUM);
  pos(5, x, y);
  snprintf(sub, sizeof(sub), "%s\xC2\xB0""F  %s%% RH", t.known ? t.state.c_str() : "?",
           h.known ? h.state.c_str() : "?");
  tile(x, y, tw, th, false, "Indoor", sub);
}

void render() {
  btns.clear();
  canvas.fillScreen(P.bg);
  drawHeader();
  if (page == PAGE_LIGHTS) drawLights();
  else if (page == PAGE_SCENES) drawScenes();
  else drawHome();
  drawTabBar();
  canvas.pushSprite(0, 0);
  dirty = false;
}

}  // namespace

namespace ui {

void begin() {
  M5.Display.setRotation(1);  // landscape 1280x720
  M5.Display.setBrightness(180);
  canvas.setColorDepth(16);
  canvas.setPsram(true);
  canvas.createSprite(M5.Display.width(), M5.Display.height());
  P = {col(14, 17, 24),  col(30, 35, 46), col(46, 56, 78), col(255, 176, 46),
       col(238, 241, 246), col(138, 146, 160), col(255, 120, 90), col(110, 210, 140)};
}

void loop() {
  M5.update();
  auto t = M5.Touch.getDetail();
  if (t.wasPressed()) {
    for (auto& b : btns) {
      if (t.x >= b.x && t.x < b.x + b.w && t.y >= b.y && t.y < b.y + b.h) {
        b.fn();
        dirty = true;
        break;
      }
    }
  }

  struct tm tm;
  uint32_t minute = getLocalTime(&tm, 0) ? tm.tm_hour * 60 + tm.tm_min : 0;
  if (minute != lastMinute) { lastMinute = minute; dirty = true; }
  if (ha::version() != lastVersion) { lastVersion = ha::version(); dirty = true; }

  static bool lastLink = false;
  bool link = WiFi.status() == WL_CONNECTED && ha::online();
  if (link != lastLink) { lastLink = link; dirty = true; }

  if (dirty) render();
  delay(10);
}

}  // namespace ui
