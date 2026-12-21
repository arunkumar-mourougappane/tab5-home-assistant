#pragma once
#include <lvgl.h>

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
