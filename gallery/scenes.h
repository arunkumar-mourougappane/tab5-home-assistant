#pragma once
#include <lvgl.h>

struct Scene {
  const char* name;
  uint32_t duration_ms;
  void (*build)(lv_obj_t* root);
};

extern const Scene kScenes[];
extern const int kSceneCount;

// Automated checks that need no one watching the screen. Prints PASS/FAIL lines, returns failure count.
int run_asset_checks();

// Deletes timers created by the last scene.
void scenes_cleanup();

// Timer owned by the current scene (deleted when the scene ends).
lv_timer_t* scene_timer(lv_timer_cb_t cb, uint32_t period, void* user);
