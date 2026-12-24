#pragma once
#include <lvgl.h>

#include "climate_view.h"
#include "ctl_view.h"
#include "light_view.h"
#include "media_view.h"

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
// pinned: the sheet is the whole app (no close button). Not pinned: it opens over another screen, has a close button, and
// is deleted after it closes; live_sheet_on_closed() is told.
void thermo_live_show(lv_obj_t* root, const char* name, const ThermoHooks& hooks, bool pinned = true);
void thermo_live_apply(const hacore::ClimateView& view);
// Home Assistant refused a service call (not "no answer": a refusal comes back in tens of milliseconds). If an edit is waiting for
// its echo it will never get one, so the sheet goes back to what the thermostat reports now, at once. `code` is the error code
// Home Assistant gave; it decides the wording ("value not allowed" and "the thermostat did not take it" are different advice).
void thermo_live_rejected(const char* code);
// `text` is the header status (nullptr: "Connected"). While not online the controls are covered by a veil, the readings
// show as last known, and a tap says the change was not sent.
void thermo_live_status(const char* text, bool online);
// Width in pixels of `text` in the header status font, to check the strings fit.
int thermo_live_status_width(const char* text);
#ifdef THERMO_SELFTEST
int thermo_live_selftest();   // the thermostat sheet driven by a script with fake states and recording hooks; returns failures
#endif
#ifdef THERMO_SHOTS
void thermo_live_shots();   // the sheet in each state, dumped as pixels over serial
#endif
#ifdef LIVE_SELFTEST
void thermo_live_simulate(int what);   // 0 tap on the veil, 1 the + button, 2 a tap on an unavailable chip
// An edit as a finger would make it, with nothing sent: 0 leaves HA showing the old value (the hold ends in a verdict),
// 1 has HA show the new value (the hold ends in an echo). They return false when the sheet has no such control.
bool lamp_live_simulate(int what);
bool media_live_simulate(int what);
#endif

// ---- lamp sheet on live data -------------------------------------------------------------------------------
// Tabs come from the light's capabilities (White, Colour, Effects). Same rules as the thermostat: calls on the LVGL
// thread, values go out when the finger lifts, a veil covers the sheet while the session is not live.
struct LampHooks {
  void (*power)(bool on);
  void (*brightness)(int percent);
  void (*kelvin)(int kelvin);
  void (*hs)(int hue, int sat);
  void (*effect)(int index);
};
void lamp_live_show(lv_obj_t* root, const char* name, const hacore::Capabilities& caps, const LampHooks& hooks, bool pinned = true);
void live_sheet_on_closed(void (*cb)());   // after a not-pinned live sheet has closed and been deleted
bool live_sheet_open();
void live_sheet_close();                   // as the close button does; a no-op when no live sheet is open
void lamp_live_apply(const hacore::LightView& view);
void lamp_live_status(const char* text, bool online);

// ---- media player sheet on live data -----------------------------------------------------------------------------
// Blocks come from the capabilities: power, play/pause with previous and next, volume (slider or steps) and mute, and a
// row of sources. Same rules as the lamp: a veil while the session is not live, values held for 6 s after an edit (15 s
// for power: a TV or projector can take that long to wake) and a verdict when Home Assistant does not show the change.
struct MediaHooks {
  void (*power)(bool on);
  void (*play_pause)(bool playing_now);   // the state before the tap
  void (*previous)();
  void (*next)();
  void (*volume)(int percent);
  void (*volume_step)(bool up);
  void (*mute)(bool mute);
  void (*source)(int index);
};
void media_live_show(lv_obj_t* root, const char* name, const hacore::Capabilities& caps, const MediaHooks& hooks, bool pinned = true);
void media_live_apply(const hacore::MediaView& view);
void media_live_status(const char* text, bool online);

// ---- humidifier, purifier and vacuum sheets on live data ---------------------------------------------------------
// One layout over hacore's CtlSheet: power, sliders, choices and action buttons as the entity reports them. `control` is an
// index into the CtlSheet the sheet was built from (hacore::ctl_sheet(caps)); `value` is as in ctl_view.h. Same rules as the
// lamp: a veil while the session is not live, values held for 6 s after an edit, a verdict when Home Assistant does not show it.
struct CtlHooks {
  void (*cmd)(int control, int value);
};
void ctl_live_show(lv_obj_t* root, const char* name, const hacore::Capabilities& caps, const CtlHooks& hooks, bool pinned = true);
void ctl_live_apply(const hacore::CtlView& view);
void ctl_live_status(const char* text, bool online);
