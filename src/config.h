#pragma once
#include <Arduino.h>

#define FW_VERSION "1.0"
#define SCREEN_W 160
#define SCREEN_H 82

#define HEADER_H 12
#define FOOTER_H 10
#define BODY_Y   HEADER_H
#define BODY_H   (SCREEN_H - HEADER_H - FOOTER_H)

// RGB565 Colors (version-safe across Arduino_GFX releases)
#define COL_BLACK     0x0000
#define COL_WHITE     0xFFFF
#define COL_GRAY      0x7BEF
#define COL_DARKGRAY  0x2104
#define COL_CARD      0x10A2
#define COL_CYAN      0x07FF
#define COL_GREEN     0x07E0
#define COL_AMBER     0xFD20
#define COL_VIOLET    0xB1DF
#define COL_RED       0xF800
#define COL_YELLOW    0xFFE0
#define COL_BLUE      0x3B9F

// LEDC PWM channels (ESP32 Arduino Core 2.x)
#define LEDC_CH_BL    0
#define LEDC_CH_BUZ   1

// Button events
enum BtnEvent : uint8_t {
    BTN_NONE = 0,
    BTN_A_SHORT,
    BTN_A_LONG,
    BTN_B_SHORT,
    BTN_B_LONG,
    BTN_C_SHORT,
    BTN_C_LONG
};

// App identifiers
enum AppId : uint8_t {
    APP_MENU = 0,
    APP_OTA,
    APP_FILES,
    APP_CALC,
    APP_POMODORO,
    APP_SETTINGS
};

struct ThemeDef {
    const char* name;
    uint16_t accent;
    uint16_t accentDim;
};

static const ThemeDef THEMES[] = {
    { "Cyan",   COL_CYAN,   0x0333 },
    { "Green",  COL_GREEN,  0x0320 },
    { "Amber",  COL_AMBER,  0x8280 },
    { "Violet", COL_VIOLET, 0x50D0 },
    { "Red",    COL_RED,    0x7800 },
    { "Mono",   COL_WHITE,  0x4208 }
};
static const uint8_t THEME_COUNT = sizeof(THEMES) / sizeof(THEMES[0]);

struct DeviceSettings {
    String wifiSsid;
    String wifiPass;
    uint8_t brightness;    // 10..100
    uint8_t themeIdx;      // 0..THEME_COUNT-1
    uint16_t sleepSec;     // 0=Off, 30, 60, 180, 300
    bool pocketLock;       // Auto-lock on idle or manual
    bool bootWifiAsk;      // Prompt to reconnect saved Wi-Fi on boot
    bool buzzerOn;         // Buzzer alerts enabled
    uint8_t pomFocusMin;   // 10, 15, 25, 45
    uint8_t pomBreakMin;   // 3, 5, 10
};
