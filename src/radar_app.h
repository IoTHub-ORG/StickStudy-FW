#pragma once
#include <Arduino.h>
#include "config.h"

enum RadarTrigMode : uint8_t {
    RADAR_TRIG_ANY = 0,       // Any target motion (TD active)
    RADAR_TRIG_APPROACH = 1,  // Approaching hand/person only (TD + PD approaching)
    RADAR_TRIG_DEPART = 2,    // Departing hand/person only (TD + PD departing)
    RADAR_TRIG_DOUBLE = 3     // Double-wave (2 triggers within 1.5s, zero false positives)
};

enum RadarAction : uint8_t {
    RACT_WAKE_ONLY = 0,       // 1. Wake screen & reset idle timer
    RACT_CLOCK_SAVER,         // 2. Open Clock / Animated Screen Saver
    RACT_CHIME_BEEP,          // 3. Pleasant double-chime buzzer
    RACT_SENTRY_ALARM,        // 4. Desk Sentry Alarm (siren + red strobe + RTC log)
    RACT_STOPWATCH,           // 5. Start / Toggle live Stopwatch
    RACT_FOCUS_POMODORO,      // 6. Launch Focus Mode (Pomodoro)
    RACT_OPEN_AI,             // 7. Launch AI Voice Tutor
    RACT_OPEN_ROUTINE,        // 8. Open Daily Routine checklist
    RACT_OPEN_FILES,          // 9. Open Files & Formula Sheets
    RACT_POCKET_LOCK,         // 10. Lock screen (Pocket Lock)
    RACT_TOGGLE_DIM,          // 11. Toggle Dim (15%) <-> Full Brightness
    RACT_FLASH_LED,           // 12. Flash GPIO 19 Red/IR LED 3x
    RACT_BT_PLAY_PAUSE,       // 13. BT Tablet/Phone: Play / Pause Media
    RACT_BT_NEXT_TRACK,       // 14. BT Tablet/Phone: Next Track
    RACT_BT_PREV_TRACK,       // 15. BT Tablet/Phone: Previous Track
    RACT_BT_VOL_UP,           // 16. BT Tablet/Phone: Volume Up
    RACT_BT_VOL_DOWN,         // 17. BT Tablet/Phone: Volume Down
    RACT_BT_SCROLL_DOWN,      // 18. BT Tablet/Phone: Scroll Down (Hands-Free Read)
    RACT_COUNT
};

struct RadarState {
    bool target;              // Raw Target Detect (true = motion detected)
    bool approaching;         // Phase Detect (true = approaching, false = departing)
};

void radarInit();
RadarState radarRead();
const char* radarActionName(uint8_t act);
const char* radarTrigModeName(uint8_t mode);
bool radarActionNeedsBle(uint8_t act);

// Calibration wizard (called from Settings -> 60GHz Radar)
void radarRunCalibrate();

// Background poller (called from main loop() when cfg.radarEnabled is true)
bool radarPollBackground();

// Main Menu "Radar" App (Live 60GHz Desk Dock + Action Selector + BT Media)
void appRadarRun();
