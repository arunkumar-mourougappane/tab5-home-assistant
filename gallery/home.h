#pragma once
// The home screen: a top bar with the connection and one card per room. Tapping a room opens a modal sheet with that
// room's tiles. Tiles exist only while a room is open (a tile is about 7 objects; all 67 entities at once would take
// about 165 KB of internal heap). Everything here runs on the LVGL thread.
#include <lvgl.h>

#include <string>
#include <vector>

#include "egg.h"
#include "profile.h"
#include "tile_view.h"

struct HomeHooks {
  void (*tap)(int entity);    // the tile itself; `entity` indexes Profile::entities
  void (*more)(int entity);   // the "⋯" button, shown for kinds that have a sheet
  void (*settings)();         // the Settings button on the status card: the owner calls home_open_settings()
  void (*ambient)();          // the Clock screen button on the status card: the owner shows the clock screen and dims
  bool (*power)(int entity, bool on);   // the quick switch on a room card: turn one lamp or plug on or off; false when it could not be sent. May be null (no switch)
};

void home_show(lv_obj_t* root, const hacore::Profile& profile, const HomeHooks& hooks);
// Update what an entity's tile shows. Safe while its room is not open: it is kept for when it is, and the room card's
// "N on" count follows.
void home_set_tile(int entity, const hacore::TileState& state);
// The ribbon's status cluster: Home Assistant, Wi-Fi and battery as symbols. Healthy is symbols only; a fault changes its
// symbol's shape and colour and adds a short word. Tap the cluster for the details card.
struct HomeLink {
  enum Ha { Ok, Connecting, Reconnecting, Rejected } ha = Connecting;
  bool wifi_up = false;
  int rssi = 0;              // dBm, while wifi_up
  int battery = -1;          // percent, -1 when not reported
  bool charging = false;
  int dim_after_s = 60;      // shown on the details card
};
void home_link(const HomeLink& link);   // cheap to call every second: it redraws only what changed
// A line in coral for a few seconds: in the open room's header, or in the top bar when none is open.
void home_note(const char* text);

int home_rooms();                     // room cards on screen
void home_open_room(int card);        // as a tap on the right of the card does
void home_toggle_room(int card);      // as a tap on the left of the card does: the room's lamps and plugs all off if any is on, else all on
void home_close_room();               // as the close button does; a no-op when none is open
bool home_room_open();
int home_room_of(int entity);         // card index of an entity's room, -1 when it has none on screen
void home_open_status();                // as a tap on the ribbon's symbols does
void home_close_status();
void home_set_motion(bool reduced);   // tile motion on or off; open tiles follow at once

// The settings sheet: which screen the panel starts on, when it dims, and how bright it is. Every change goes to `changed` at
// once (so the brightness can follow the slider); `closed` runs after the sheet is gone, which is when to save.
struct HomeSettings {
  bool start_clock = false;   // start on the clock screen instead of the home screen
  int dim_after_s = 60;       // 30, 60, 120, 300 or 600 are the choices; another saved value shows no choice selected
  int brightness = 80;        // percent, 10 to 100
  bool reduced_motion = false;   // playing media, fans and vacuums stay still on their tiles
};
// What the "Set up from a computer" card shows. The owner fills it; this file knows nothing of the server behind it.
struct LanInfo {
  bool on = false;
  char pin[8] = {};          // six digits
  char address[40] = {};     // the panel's address on the home network
  char host[40] = {};        // gundam-XXXX.local
  int seconds_left = 0;      // until the service turns itself off
  bool editing = false;      // someone has signed in
};
// What the About tab shows: seven rows, each a main value and a detail to its right, then the licence and the spelled-out name. The owner fills
// it (the panel's name, address, memory and so on are not this file's to know) and it is asked again every 2 s while the tab is open.
// `tone` colours a row's main value: 0 plain, 1 healthy (mint), 2 waiting (amber), 3 fault (coral).
struct AboutInfo {
  struct Row { char main[64] = {}; char side[64] = {}; int tone = 0; };
  Row row[7];   // Version, Build, Panel, Address, Wi-Fi, Home Assistant, Memory
  char licence[64] = {}, expansion[96] = {};
};
struct SettingsHooks {
  void (*changed)(const HomeSettings& now);
  void (*closed)();
  bool (*lan_set)(bool on);        // the "Set up from a computer" switch; false when it could not start. May be null
  bool (*lan_get)(LanInfo& now);   // called every second while the sheet is open. May be null
  void (*setup_again)();   // after the person confirmed "Set up again"; the owner closes the sheet and restarts into the setup mode. May be null
  void (*about)(AboutInfo& out);   // fills the About tab. May be null: there is no About tab
  void (*egg)(EggInfo& out);       // fills the hidden start-up sequence (seven taps on the Version row). May be null: it does nothing
  bool (*erase)();                 // after the person confirmed "Erase everything": deletes the saved details and layout and restarts, so it returns only
                                   // when something could not be deleted (false). May be null: there is no such button
  int (*devices)(const std::vector<std::string>& hidden);   // after "Save and restart" on the Devices tab, with the ids of every hidden device: 0 saved (the owner
                                   // restarts, so it does not return), 1 the saved layout changed meanwhile, 2 nothing would be shown, 3 could not save.
                                   // May be null: there is no Devices tab
};
void home_open_settings(const HomeSettings& now, const SettingsHooks& hooks);
void home_close_settings();
void home_settings_tab(int i);   // 0 Display, 1 Setup, 2 About (for tests and screenshots)
bool home_settings_open();
#ifdef DEVICES_SHOT
void home_debug_dev_toggle(int row);   // debug builds only: a tap on a row of the Devices tab
void home_debug_dev_scroll(int y);
int home_debug_dev_rows();
#endif
#ifdef ERASE_SHOT
void home_debug_setup_ask(int mode);   // debug builds only: the Setup tab's bottom row in state 0, 1 or 2 (see setup_ask)
void home_debug_erase_go();            // debug builds only: the Erase button's action (the debug hook never erases)
#endif
#ifdef EGG_SHOT
void home_debug_version_taps(int n);   // debug builds only: n taps on the About tab's Version row, without a finger
#endif
#if defined(PRESS_DEMO) || defined(PRESS_STRESS)
// Debug builds only: put a room card or the open room's tile into the pressed state without a finger.
void home_debug_press_card(int card, bool on);
void home_debug_press_tile(int tile, bool on);
#endif
