#pragma once
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <LittleFS.h>
#include <vector>
#include <time.h>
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

BtnEvent halPollButtons();
void halResetIdleTimer();
void halCheckIdleAndSleep();
void halEnterPocketLock();
void halEnterScreenSaver(bool autoSleepAfter = false);
void halEnterDeepSleep();
void halPowerOff();

// Built-in BM8563 Hardware RTC + Wi-Fi NTP Time Sync
bool rtcReadFromHardware();
bool rtcWriteFromSystem();
bool rtcSyncNTP(uint32_t timeoutMs = 4500);
bool rtcHasValidTime();
bool rtcGetLocalTime(struct tm* outTm);
String rtcFormatUtcOffset(int16_t mins);

// NVS Settings (separate from LittleFS study files)
void settingsLoad();
void settingsSave();
void settingsSaveWifi(const String& ssid, const String& pass);
void settingsClearWifi();
void settingsSaveStt(const String& url, const String& key, const String& model);
void settingsSaveLlm(const String& url, const String& key, const String& model);
void settingsSaveOtaUrl(const String& url);
void settingsSaveOtaSig(const String& sig);
void settingsSaveImu();
void settingsResetImu();
void settingsSaveRadar();
void settingsResetDefaults();

uint16_t pageMemLoad(const String& path);
void pageMemSave(const String& path, uint16_t page);

std::vector<String> pinsLoadAll();
bool pinsIsPinned(const String& path);
bool pinsToggle(const String& path);
void pinsRemove(const String& path);

// Dynamic Customizable UI Colors
uint16_t uiContrastOn(uint16_t bgRgb565);
uint16_t uiPrimary();
uint16_t uiSecondary();
uint16_t uiBg();
uint16_t uiText();
uint16_t uiCardBg();

inline uint16_t themeAccent()    { return uiPrimary(); }
inline uint16_t themeAccentDim() { return uiSecondary(); }
