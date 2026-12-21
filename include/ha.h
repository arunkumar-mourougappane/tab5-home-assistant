#pragma once
#include <Arduino.h>

// Snapshot of one Home Assistant entity (only the fields the dashboard uses).
struct Entity {
  bool known = false;  // false until the entity has been seen in a poll
  String state;
  String title;  // media_title
  float temp = NAN;  // weather temperature attribute
};

namespace ha {
void begin();                         // start Wi-Fi + background worker
Entity get(const char* entityId);     // thread-safe copy
void call(const char* domain, const char* service, const char* entityId);  // async
bool online();                        // last poll succeeded
uint32_t version();                   // bumped after every successful poll
}  // namespace ha
