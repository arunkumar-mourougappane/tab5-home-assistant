#pragma once
// The alert banner (03-ux-spec.md, Alerts): a card that drops from the top over everything, including the clock screen, and goes on a tap or
// when its time is up. Up to four wait their turn. Everything here runs on the LVGL thread.
#include <lvgl.h>

#include <cstdint>

// coral: an event in the house; amber: a fault of the link; mint: a notice, nothing to do.
enum BannerTone { kBannerCoral, kBannerAmber, kBannerMint };

// `icon` is a 40 px icon name. `animate` false: it just appears (Reduced motion). `show_ms` is how long it stays. `hint` is the small text on the
// right (null: "Tap to close"). `on_tap`, if given, is called after the banner is gone when it is tapped (not when its time runs out). A banner
// that stays longer than 7 s gives way to one that arrives: its time is cut to 7 s from then.
void banner_show(const char* text, BannerTone tone, const char* icon, bool animate, uint32_t show_ms = 7000, const char* hint = nullptr,
                 void (*on_tap)() = nullptr);
bool banner_visible();
