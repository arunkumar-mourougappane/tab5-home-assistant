#include <M5Unified.h>

#include "ha.h"
#include "ui.h"

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);
  ui::begin();
  ha::begin();
}

void loop() 
{ 
  ui::loop(); 
}
