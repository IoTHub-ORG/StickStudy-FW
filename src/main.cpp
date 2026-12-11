#include <Arduino.h>
#include "config.h"
#include "hal.h"
#include "ui.h"
#include "wifi_ota.h"
#include "files_app.h"
#include "routine_app.h"
#include "ai_app.h"
#include "airmouse_app.h"
#include "radar_app.h"
#include "calc_app.h"
#include "pomodoro_app.h"
#include "settings_app.h"

struct MenuItem {
    AppId id;
    const char* name;
    const char* desc;
};

static const MenuItem MAIN_MENU[] = {
    { APP_OTA,      "OTA",      "Wi-Fi, Files & Tasks" },
    { APP_FILES,    "Files",    "Notes, Formulas, JPG" },
    { APP_ROUTINE,  "Routine",  "Daily Tasks & Check"  },
    { APP_AI,       "AI",       "Voice Doubt Tutor"    },
    { APP_AIRMOUSE, "AirMouse", "BT Mouse & Gestures"  },
    { APP_RADAR,    "Radar",    "60GHz Desk & Actions" },
    { APP_CALC,     "Calc",     "Grid Math Calculator" },
    { APP_POMODORO, "Pomodoro", "Focus Sprint Timer"   },
    { APP_CLOCK,    "Clock",    "Live Time & Saver"    },
    { APP_SETTINGS, "Settings", "UI, IMU, Radar, Mic"  }
};
static const int MENU_COUNT = sizeof(MAIN_MENU) / sizeof(MAIN_MENU[0]);

static int s_menuIdx = 0;
static bool s_menuRedraw = true;
static uint32_t s_lastHeaderMs = 0;

static void drawSplash() {
    uint16_t bg = uiBg();
    gfx->fillScreen(bg);
    gfx->drawRoundRect(2, 2, SCREEN_W - 4, SCREEN_H - 4, 4, uiPrimary());
    gfx->setTextSize(2);
    gfx->setTextColor(uiPrimary(), bg);
    gfx->setCursor(20, 18);
    gfx->print("StickStudy");
    gfx->setTextSize(1);
    gfx->setTextColor(uiText(), bg);
    gfx->setCursor(31, 42);
    gfx->printf("Revision FW v%s", FW_VERSION);
    gfx->setTextColor(COL_GRAY, bg);
    gfx->setCursor(24, 56);
    gfx->printf("FS:%s RTC:%s Bat:%u%%",
        g_fsReady ? "OK" : "ER",
        rtcHasValidTime() ? "OK" : "--",
        halGetBatteryPercent());
    halBeep(1800, 30);
    delay(650);
}

static void drawMainMenu() {
    uint16_t bgMain = uiBg();
    uint16_t cBg = uiCardBg();
    uint16_t prim = uiPrimary();

    gfx->fillScreen(bgMain);
    uiDrawHeader("StickStudy");

    const auto& cur = MAIN_MENU[s_menuIdx];

    gfx->setTextSize(1);
    gfx->setTextColor(COL_GRAY, bgMain);
    gfx->setCursor(3, 36);
    gfx->print("<");
    gfx->setCursor(SCREEN_W - 9, 36);
    gfx->print(">");

    gfx->fillRoundRect(14, 14, 132, 54, 5, cBg);
    gfx->drawRoundRect(14, 14, 132, 54, 5, prim);

    uiDrawAppIcon(cur.id, 18, 20, prim);

    gfx->setTextSize(2);
    gfx->setTextColor(uiContrastOn(cBg), cBg);
    gfx->setCursor(46, 24);
    gfx->print(cur.name);

    gfx->setTextSize(1);
    gfx->setTextColor(COL_GRAY, cBg);
    int descW = strlen(cur.desc) * 6;
    gfx->setCursor(14 + (132 - descW) / 2, 48);
    gfx->print(cur.desc);

    int startX = (SCREEN_W - (MENU_COUNT * 7)) / 2;
    for (int i = 0; i < MENU_COUNT; i++) {
        uint16_t dc = (i == s_menuIdx) ? prim : uiSecondary();
        gfx->fillCircle(startX + i * 7 + 3, 62, 2, dc);
    }

    uiDrawFooter("A:Open  B:Next  C:Prev");
}

void setup() {
    Serial.begin(115200);
    halInit();
    drawSplash();
    wifiBootPrompt();
    s_menuRedraw = true;
}

void loop() {
    if (s_menuRedraw) {
        s_menuRedraw = false;
        drawMainMenu();
        s_lastHeaderMs = millis();
    }

    if (millis() - s_lastHeaderMs > 5000) {
        s_lastHeaderMs = millis();
        uiDrawHeader("StickStudy");
    }

    BtnEvent ev = halPollButtons();
    if (ev == BTN_B_SHORT) {
        s_menuIdx = (s_menuIdx + 1) % MENU_COUNT;
        halBeep(1100, 10);
        s_menuRedraw = true;
    } else if (ev == BTN_C_SHORT) {
        s_menuIdx = (s_menuIdx + MENU_COUNT - 1) % MENU_COUNT;
        halBeep(1100, 10);
        s_menuRedraw = true;
    } else if (ev == BTN_C_LONG) {
        if (cfg.idleMode == IDLE_SCREEN_SAVER) halEnterScreenSaver(false);
        else halEnterPocketLock();
        s_menuRedraw = true;
    } else if (ev == BTN_A_SHORT) {
        halBeep(1600, 20);
        switch (MAIN_MENU[s_menuIdx].id) {
            case APP_OTA:      appOtaRun();                break;
            case APP_FILES:    appFilesRun();              break;
            case APP_ROUTINE:  appRoutineRun();            break;
            case APP_AI:       appAiRun();                 break;
            case APP_AIRMOUSE: appAirMouseRun();           break;
            case APP_RADAR:    appRadarRun();              break;
            case APP_CALC:     appCalcRun();               break;
            case APP_POMODORO: appPomodoroRun();           break;
            case APP_CLOCK:    halEnterScreenSaver(false); break;
            case APP_SETTINGS: appSettingsRun();           break;
            default: break;
        }
        s_menuRedraw = true;
    }

    if (radarPollBackground()) {
        s_menuRedraw = true;
    }

    halCheckIdleAndSleep();
    delay(12);
}
