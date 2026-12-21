#pragma once
#include <lvgl.h>

#include "climate_view.h"

// Device control sheets (docs/design: "Tab5 device control sheets" mockup), built from gallery/ui.h.
// Each scene builds one sheet over a dimmed dashboard, slides it up, then a scripted driver cycles tabs
// and sweeps controls the way a finger would. Build cost, object count, heap and fps are logged.
void scene_sh_lamp(lv_obj_t* root);
void scene_sh_group(lv_obj_t* root);
void scene_sh_thermostat(lv_obj_t* root);
void scene_sh_thermo_auto(lv_obj_t* root);
void scene_sh_humidifier(lv_obj_t* root);
void scene_sh_purifier(lv_obj_t* root);
void scene_sh_vacuum(lv_obj_t* root);
void scene_sh_media(lv_obj_t* root);
void scene_sh_tv(lv_obj_t* root);
void scene_sh_door(lv_obj_t* root);
void scene_sh_plug(lv_obj_t* root);

void scene_sh_vac_fade(lv_obj_t* root);
void scene_sh_vac_cut(lv_obj_t* root);

int sheets_selftest();   // thermostat setpoint rules; returns failures
void sheets_cleanup();   // frees draw buffers and the Sheet struct of the last scene

// ---- thermostat sheet on live data (the live app, not the gallery) ----------------------------------------
// The user's changes go out through these hooks; Home Assistant's state comes in through thermo_live_apply() and the
// connection through thermo_live_status(). All calls are made on the LVGL thread. A hook may be null.
struct ThermoHooks {
  void (*mode)(int mode);                          // 0 off, 1 heat, 2 cool, 3 auto
  void (*setpoint)(int mode, int lo, int hi);      // sent when the finger lifts or 0.7 s after the last +/- tap
  void (*fan)(int fan);                            // 0 auto, 1 on, 2 circulate
};
void thermo_live_show(lv_obj_t* root, const char* name, const ThermoHooks& hooks);
void thermo_live_apply(const hacore::ClimateView& view);
// `text` is the header status (nullptr: "Connected"). While not online the controls are covered by a veil, the readings
// show as last known, and a tap says the change was not sent.
void thermo_live_status(const char* text, bool online);
// Width in pixels of `text` in the header status font, to check the strings fit.
int thermo_live_status_width(const char* text);
#ifdef LIVE_SELFTEST
void thermo_live_simulate(int what);   // 0 tap on the veil, 1 the + button, 2 a tap on an unavailable chip
#endif
