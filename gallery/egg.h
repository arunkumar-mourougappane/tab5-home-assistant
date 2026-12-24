#pragma once
// The hidden start-up sequence on the About tab (docs/design/07-provisioning.md section 9a): checks tick to OK on the left, G U N D A M down
// the middle and spelled out, readout bars on the right, a progress bar and SYSTEM READY at the bottom, about 7 s. Every reading comes from the
// firmware (the owner fills EggInfo when it starts). A tap anywhere ends it. The objects exist only while it plays. Everything here runs on the
// LVGL thread.
#include <lvgl.h>

// A picture behind everything (the owner has it or not): `rle` is the converter's output (tools/make_boot_art.py): one byte a pixel, run-length
// coded, tint in the top two bits and ink in the low six. It is mixed with the background at `peak_pct` of each tint's strength.
struct EggArt {
  int w = 0, h = 0;
  const unsigned char* rle = nullptr;
  unsigned long rle_len = 0;
  unsigned tint[3] = {};   // 0xRRGGBB
  int peak_pct = 40;
};

struct EggInfo {
  struct Row { char name[24] = {}; char value[16] = {}; };
  struct Bar { char name[12] = {}; char value[20] = {}; int pct = 0; };
  char title[40] = {}, version[16] = {};      // top of the screen, left and right
  char initials[8] = {};                      // "GUNDAM"
  char words[6][16] = {};                     // "GENERAL", "UNIFIED", ...: the first letter is the initial
  char expansion[96] = {};                    // appears under them when they are spelled
  Row rows[9];
  int nrows = 0;
  Bar bars[4];
  int nbars = 0;
  bool reduced = false;                       // Reduced motion: everything at once
  EggArt art;                                 // w == 0: none
};

void egg_show(lv_obj_t* root, const EggInfo& info);
bool egg_open();
void egg_close();    // a no-op when it is not playing
