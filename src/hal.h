#pragma once
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <LittleFS.h>
#include <vector>
#include "config.h"

extern Arduino_GFX* gfx;
extern DeviceSettings cfg;
extern bool g_fsReady;
extern bool g_locked;
extern bool g_sleepInhibit;
extern uint32_t g_lastActivityMs;

void halInit();
void halSetBrightness(uint8_t pct);
void halBeep(uint16_t freq, uint16_t durationMs);
float halGetBatteryVoltage();
uint8_t halGetBatteryPercent();

// Button polling (debounced short + long press)
BtnEvent halPollButtons();
void halResetIdleTimer();
void halCheckIdleAndSleep();
void halEnterPocketLock();
void halEnterDeepSleep();
void halPowerOff();

// NVS Settings (completely separate from LittleFS study files)
void settingsLoad();
void settingsSave();
void settingsSaveWifi(const String& ssid, const String& pass);
void settingsClearWifi();
void settingsResetDefaults();

// Per-file Page Memory (NVS namespace "pages")
uint16_t pageMemLoad(const String& path);
void pageMemSave(const String& path, uint16_t page);

// Pinned Formula Sheets (NVS namespace "pins")
std::vector<String> pinsLoadAll();
bool pinsIsPinned(const String& path);
bool pinsToggle(const String& path);
void pinsRemove(const String& path);

inline uint16_t themeAccent() {
    return THEMES[cfg.themeIdx % THEME_COUNT].accent;
}
inline uint16_t themeAccentDim() {
    return THEMES[cfg.themeIdx % THEME_COUNT].accentDim;
}
