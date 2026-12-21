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
// The user's changes go out through these hooks; Home Assistant's state comes in through thermo_live_apply().
// All calls are made on the LVGL thread. A hook may be null.
struct ThermoHooks {
  void (*mode)(int mode);                          // 0 off, 1 heat, 2 cool, 3 auto
  void (*setpoint)(int mode, int lo, int hi);      // sent when the finger lifts or 0.7 s after the last +/- tap
  void (*fan)(int fan);                            // 0 auto, 1 on, 2 circulate
};
void thermo_live_show(lv_obj_t* root, const char* name, const ThermoHooks& hooks);
// `status` is the text in the sheet's top-right (nullptr: "Connected"); `bad` makes it a warning colour.
void thermo_live_apply(const hacore::ClimateView& view, const char* status, bool bad);
bool thermo_live_closed();
void thermo_live_reopen();
