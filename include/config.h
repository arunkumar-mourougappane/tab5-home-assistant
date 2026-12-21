#pragma once
// Dashboard layout: which Home Assistant entities appear where.
// Entity ids come from the live HA instance; edit here to change the dashboard.

#define TZ_POSIX "CST6CDT,M3.2.0,M11.1.0"  // America/Chicago
#define POLL_MS 5000

struct Room {
  const char* name;
  const char* slug;  // light.<slug>_<slug>, scene.<slug>_<slug>_<scene>
};

static const Room ROOMS[] = {
    {"Living Room", "living_room"}, {"Kitchen", "kitchen"},
    {"Bedroom", "bedroom"},         {"Home Office", "home_office"},
    {"Hallway", "hallway"},         {"Entrance", "entrance"},
};
static const int N_ROOMS = sizeof(ROOMS) / sizeof(ROOMS[0]);

struct SceneDef {
  const char* label;
  const char* suffix;
};

static const SceneDef SCENES[] = {
    {"Bright", "bright"}, {"Energize", "energize"}, {"Concentrate", "concentrate"},
    {"Read", "read"},     {"Relax", "relax"},       {"Night", "nightlight"},
};
static const int N_SCENES = sizeof(SCENES) / sizeof(SCENES[0]);

#define E_WEATHER "weather.forecast_home"
#define E_PERSON "person.luna_ii"
#define E_FRONT_DOOR "binary_sensor.hue_secure_contact_sensor_2_opening"
#define E_PATIO_DOOR "binary_sensor.living_room_patio_door_opening"
#define E_VACUUM "vacuum.qrevo_s_pro_series"
#define E_PURIFIER "fan.core_400s_series"
#define E_PM25 "sensor.core_400s_series_pm2_5"
#define E_HUMIDIFIER "humidifier.sprout_evaporative_humidifier"
#define E_ROOM_TEMP "sensor.sprout_evaporative_humidifier_temperature"
#define E_ROOM_HUM "sensor.sprout_evaporative_humidifier_humidity"
#define E_MEDIA "media_player.soundwave"
