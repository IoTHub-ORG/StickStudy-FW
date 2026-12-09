#include <Arduino.h>
#include "config.h"
#include "hal.h"
#include "ui.h"
#include "wifi_ota.h"
#include "files_app.h"
#include "calc_app.h"
#include "pomodoro_app.h"
#include "settings_app.h"

struct MenuItem {
    AppId id;
    const char* name;
    const char* desc;
};

static const MenuItem MAIN_MENU[] = {
    { APP_OTA,      "OTA",      "Wi-Fi & Web Upload"   },
    { APP_FILES,    "Files",    "Notes, Formulas, JPG" },
    { APP_CALC,     "Calc",     "Grid Math Calculator" },
    { APP_POMODORO, "Pomodoro", "Focus Sprint Timer"   },
    { APP_SETTINGS, "Settings", "Display, Lock, Power" }
};
static const int MENU_COUNT = sizeof(MAIN_MENU) / sizeof(MAIN_MENU[0]);

static int s_menuIdx = 0;
static bool s_menuRedraw = true;
static uint32_t s_lastHeaderMs = 0;

static void drawSplash() {
    gfx->fillScreen(COL_BLACK);
    gfx->drawRoundRect(2, 2, SCREEN_W - 4, SCREEN_H - 4, 4, themeAccent());
    gfx->setTextSize(2);
    gfx->setTextColor(themeAccent(), COL_BLACK);
    gfx->setCursor(20, 20);
    gfx->print("StickStudy");
    gfx->setTextSize(1);
    gfx->setTextColor(COL_GRAY, COL_BLACK);
    gfx->setCursor(31, 44);
    gfx->printf("Revision FW v%s", FW_VERSION);
    gfx->setCursor(31, 58);
    gfx->printf("FS:%s  Bat:%u%%", g_fsReady ? "OK" : "ERR", halGetBatteryPercent());
    halBeep(1800, 30);
    delay(650);
}

static void drawMainMenu() {
    gfx->fillScreen(COL_BLACK);
    uiDrawHeader("StickStudy");

    const auto& cur = MAIN_MENU[s_menuIdx];

    // Side navigation arrows
    gfx->setTextSize(1);
    gfx->setTextColor(COL_GRAY, COL_BLACK);
    gfx->setCursor(3, 36);
    gfx->print("<");
    gfx->setCursor(SCREEN_W - 9, 36);
    gfx->print(">");

    // Center Launcher-style card (x: 14..146, y: 14..68)
    gfx->fillRoundRect(14, 14, 132, 54, 5, COL_CARD);
    gfx->drawRoundRect(14, 14, 132, 54, 5, themeAccent());

    // 24x24 Icon on left, crisp 2x Title on right (max 8 chars = 96px -> ends at x=142)
    uiDrawAppIcon(cur.id, 18, 20, themeAccent());

    gfx->setTextSize(2);
    gfx->setTextColor(COL_WHITE, COL_CARD);
    gfx->setCursor(46, 24);
    gfx->print(cur.name);

    // Subtitle centered inside card bottom
    gfx->setTextSize(1);
    gfx->setTextColor(COL_GRAY, COL_CARD);
    int descW = strlen(cur.desc) * 6;
    gfx->setCursor(14 + (132 - descW) / 2, 48);
    gfx->print(cur.desc);

    // Page indicator dots
    int startX = (SCREEN_W - (MENU_COUNT * 8)) / 2;
    for (int i = 0; i < MENU_COUNT; i++) {
        uint16_t dc = (i == s_menuIdx) ? themeAccent() : COL_DARKGRAY;
        gfx->fillCircle(startX + i * 8 + 3, 62, 2, dc);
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
        halEnterPocketLock();
        s_menuRedraw = true;
    } else if (ev == BTN_A_SHORT) {
        halBeep(1600, 20);
        switch (MAIN_MENU[s_menuIdx].id) {
            case APP_OTA:      appOtaRun();      break;
            case APP_FILES:    appFilesRun();    break;
            case APP_CALC:     appCalcRun();     break;
            case APP_POMODORO: appPomodoroRun(); break;
            case APP_SETTINGS: appSettingsRun(); break;
            default: break;
        }
        s_menuRedraw = true;
    }

    halCheckIdleAndSleep();
    delay(12);
}
