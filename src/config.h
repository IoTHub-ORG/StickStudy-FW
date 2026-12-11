#pragma once
#include <Arduino.h>

#define FW_VERSION "2.4"
#define SCREEN_W 160
#define SCREEN_H 82

#define HEADER_H 12
#define FOOTER_H 10
#define BODY_Y   HEADER_H
#define BODY_H   (SCREEN_H - HEADER_H - FOOTER_H)

// M5StickC Plus2 built-in BM8563 RTC & MPU6886 IMU I2C pins
#define PIN_RTC_SDA   21
#define PIN_RTC_SCL   22
#define BM8563_ADDR   0x51

// RGB565 Base Colors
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
#define COL_PINK      0xF81F
#define COL_ORANGE    0xFC00
#define COL_MINT      0x47F4
#define COL_NAVY      0x000B
#define COL_CHARCOAL  0x18E3
#define COL_DARKTEAL  0x0210

// LEDC PWM channels (Ch 0 = Timer 0 Backlight; Ch 2 = Timer 1 Buzzer)
#define LEDC_CH_BL    0
#define LEDC_CH_BUZ   2

enum BtnEvent : uint8_t {
    BTN_NONE = 0,
    BTN_A_SHORT,
    BTN_A_LONG,
    BTN_B_SHORT,
    BTN_B_LONG,
    BTN_C_SHORT,
    BTN_C_LONG
};

enum AppId : uint8_t {
    APP_MENU = 0,
    APP_OTA,
    APP_FILES,
    APP_ROUTINE,
    APP_AI,
    APP_AIRMOUSE,
    APP_RADAR,
    APP_CALC,
    APP_POMODORO,
    APP_CLOCK,
    APP_SETTINGS
};

enum IdleMode : uint8_t {
    IDLE_DIRECT_SLEEP = 0,
    IDLE_POCKET_LOCK  = 1,
    IDLE_SCREEN_SAVER = 2
};

struct ColorOpt {
    const char* name;
    uint16_t rgb565;
};

static const ColorOpt COLOR_PALETTE[] = {
    { "Cyan",     COL_CYAN     }, // 0
    { "Green",    COL_GREEN    }, // 1
    { "Amber",    COL_AMBER    }, // 2
    { "Violet",   COL_VIOLET   }, // 3
    { "Red",      COL_RED      }, // 4
    { "Blue",     COL_BLUE     }, // 5
    { "Pink",     COL_PINK     }, // 6
    { "Yellow",   COL_YELLOW   }, // 7
    { "Orange",   COL_ORANGE   }, // 8
    { "Mint",     COL_MINT     }, // 9
    { "White",    COL_WHITE    }, // 10
    { "Gray",     COL_GRAY     }, // 11
    { "DarkTeal", COL_DARKTEAL }, // 12
    { "Navy",     COL_NAVY     }, // 13
    { "Charcoal", COL_CHARCOAL }, // 14
    { "Black",    COL_BLACK    }  // 15
};
static const uint8_t PALETTE_COUNT = sizeof(COLOR_PALETTE) / sizeof(COLOR_PALETTE[0]);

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
    { "Blue",   COL_BLUE,   0x11D0 },
    { "Pink",   COL_PINK,   0x780F },
    { "Mono",   COL_WHITE,  0x4208 }
};
static const uint8_t THEME_COUNT = sizeof(THEMES) / sizeof(THEMES[0]);

struct DeviceSettings {
    String wifiSsid;
    String wifiPass;
    uint8_t brightness;       // 10..100 (10 levels)
    uint8_t themeIdx;         // 0..THEME_COUNT-1
    bool useCustomColors;     // Custom Primary/Secondary/Text/Bg
    uint8_t colPrimaryIdx;
    uint8_t colSecondaryIdx;
    uint8_t colTextIdx;
    uint8_t colBgIdx;
    int16_t utcOffsetMin;     // Minutes from UTC (+330 = UTC+05:30)
    bool kbGridMode;          // true = 2D Grid (B:Horiz, C:Vert), false = Linear
    uint8_t idleMode;         // IdleMode enum
    uint16_t sleepSec;        // 0=Off, 30, 60, 180, 300
    bool bootWifiAsk;
    bool buzzerOn;
    uint8_t pomFocusMin;      // 10, 15, 25, 45
    uint8_t pomBreakMin;      // 3, 5, 10

    // Separate Browser-Configurable Speech-to-Text (STT) & Text Gen (LLM)
    String sttUrl;
    String sttKey;
    String sttModel;
    String llmUrl;
    String llmKey;
    String llmModel;

    // Microphone hardware tuning
    uint8_t micGain;          // Default 8x
    uint8_t micClkPin;        // Default 0 (SPM1423 CLK)
    uint8_t micDataPin;       // Default 34 (SPM1423 DATA)
    uint8_t micChannel;       // 0=Auto, 1=Slot0(L), 2=Slot1(R) (Default 1)
    bool micDsr16;            // true=16S (2.0MHz), false=8S (1.0MHz)
    uint16_t micMinPeak;      // Silence gate (Default 1200)

    // GitHub Auto-OTA
    String otaUrl;
    String lastOtaSig;
    bool autoOtaUpdate;

    // MPU6886 6-Axis IMU Custom Orientation & Air Mouse Settings
    float imuGyroBias[3];     // Zero-rate gyro offsets (deg/s)
    float imuCenterAcc[3];    // Neutral gravity reference vector (g)
    float imuFwdAxis[3];      // Unit vector for Forward (-Fwd = Backward)
    float imuLeftAxis[3];     // Unit vector for Left (-Left = Right)
    float imuUpAxis[3];       // Unit vector for Z-Up (-Up = Down)
    uint8_t imuTiltThresh;    // Gesture trigger angle in degrees (15..40)
    uint8_t airMouseSpeed;    // BT Air Mouse speed multiplier (1..4)
    bool handsFreeBoot;       // Remember global hands-free gesture toggle

    // 60GHz BGT60LTR11AIP Radar Settings (Grove Port Default: TD=G32, PD=G33)
    bool radarEnabled;        // Background sensing ON/OFF
    uint8_t radarTdPin;       // Default GPIO 32 (Grove Yellow)
    uint8_t radarPdPin;       // Default GPIO 33 (Grove White)
    bool radarActiveLow;      // Default true (Infineon TD is Active-LOW)
    bool radarInvertDir;      // Invert Approaching/Departing PD logic
    uint8_t radarTrigMode;    // 0=Any, 1=Approach, 2=Depart, 3=DoubleWave
    uint8_t radarAction;      // 0..17 (RadarAction enum)
    uint16_t radarCooldownMs; // 500, 1500, 3000, 5000 ms
    bool radarAutoWake;       // Auto-wake display on trigger
};
