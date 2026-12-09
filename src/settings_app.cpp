#include "settings_app.h"
#include "hal.h"
#include "ui.h"
#include "wifi_ota.h"
#include <WiFi.h>

void appSettingsRun() {
    static const uint8_t BRIGHT_OPTS[6] = { 15, 30, 50, 70, 85, 100 };
    static const uint16_t SLEEP_OPTS[5] = { 0, 30, 60, 180, 300 };
    static const int ITEM_COUNT = 13;

    int sel = 0;
    int top = 0;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            gfx->fillScreen(COL_BLACK);
            uiDrawHeader("Settings");

            const int VISIBLE = 5;
            if (sel < top) top = sel;
            if (sel >= top + VISIBLE) top = sel - VISIBLE + 1;

            for (int i = 0; i < VISIBLE && (top + i) < ITEM_COUNT; i++) {
                int idx = top + i;
                int y = BODY_Y + 2 + i * 11;
                bool act = (idx == sel);
                uint16_t bg = act ? themeAccent() : COL_BLACK;
                uint16_t fg = act ? COL_BLACK : COL_WHITE;

                gfx->fillRect(2, y, SCREEN_W - 4, 10, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(4, y + 1);

                char line[32];
                switch (idx) {
                    case 0: snprintf(line, sizeof(line), "Brightness: %u%%", cfg.brightness); break;
                    case 1: snprintf(line, sizeof(line), "UI Theme: %s", THEMES[cfg.themeIdx].name); break;
                    case 2:
                        if (cfg.sleepSec == 0) snprintf(line, sizeof(line), "Auto-Sleep: OFF");
                        else snprintf(line, sizeof(line), "Auto-Sleep: %us", cfg.sleepSec);
                        break;
                    case 3: snprintf(line, sizeof(line), "Pocket Lock: %s", cfg.pocketLock ? "ON" : "OFF"); break;
                    case 4: snprintf(line, sizeof(line), "Lock Screen Now"); break;
                    case 5: snprintf(line, sizeof(line), "Boot Wi-Fi Ask: %s", cfg.bootWifiAsk ? "ON" : "OFF"); break;
                    case 6: snprintf(line, sizeof(line), "Buzzer Sound: %s", cfg.buzzerOn ? "ON" : "OFF"); break;
                    case 7: snprintf(line, sizeof(line), "Change Wi-Fi"); break;
                    case 8: snprintf(line, sizeof(line), "Forget Wi-Fi (Safe)"); break;
                    case 9: snprintf(line, sizeof(line), "Reboot Device"); break;
                    case 10: snprintf(line, sizeof(line), "Power Off"); break;
                    case 11: snprintf(line, sizeof(line), "Reset Settings Only"); break;
                    case 12: snprintf(line, sizeof(line), "Format Study Files"); break;
                }
                gfx->print(line);
            }
            uiDrawFooter("A:Toggle B:Dn H-C:Back");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) {
            sel = (sel + 1) % ITEM_COUNT;
            redraw = true;
        } else if (ev == BTN_C_SHORT) {
            sel = (sel + ITEM_COUNT - 1) % ITEM_COUNT;
            redraw = true;
        } else if (ev == BTN_C_LONG) {
            return;
        } else if (ev == BTN_A_SHORT) {
            halBeep(1500, 18);
            switch (sel) {
                case 0: {
                    int next = 0;
                    for (int k = 0; k < 6; k++) {
                        if (BRIGHT_OPTS[k] > cfg.brightness) { next = k; break; }
                    }
                    cfg.brightness = BRIGHT_OPTS[next];
                    halSetBrightness(cfg.brightness);
                    settingsSave();
                    break;
                }
                case 1:
                    cfg.themeIdx = (cfg.themeIdx + 1) % THEME_COUNT;
                    settingsSave();
                    break;
                case 2: {
                    int next = 0;
                    for (int k = 0; k < 5; k++) {
                        if (SLEEP_OPTS[k] == cfg.sleepSec) { next = (k + 1) % 5; break; }
                    }
                    cfg.sleepSec = SLEEP_OPTS[next];
                    settingsSave();
                    break;
                }
                case 3:
                    cfg.pocketLock = !cfg.pocketLock;
                    settingsSave();
                    break;
                case 4:
                    halEnterPocketLock();
                    break;
                case 5:
                    cfg.bootWifiAsk = !cfg.bootWifiAsk;
                    settingsSave();
                    break;
                case 6:
                    cfg.buzzerOn = !cfg.buzzerOn;
                    settingsSave();
                    break;
                case 7:
                    wifiScanAndPick();
                    break;
                case 8:
                    if (uiConfirmDialog("Forget Wi-Fi", "Clear saved Wi-Fi?")) {
                        settingsClearWifi();
                        WiFi.disconnect(true);
                        uiDrawMessage("Wi-Fi", "Wi-Fi cleared!", "Study files safe.", COL_GREEN);
                        delay(900);
                    }
                    break;
                case 9:
                    ESP.restart();
                    break;
                case 10:
                    halPowerOff();
                    break;
                case 11:
                    if (uiConfirmDialog("Reset Config", "Reset UI & Wi-Fi?")) {
                        settingsResetDefaults();
                        uiDrawMessage("Settings", "Defaults restored!", "Study files safe.", COL_GREEN);
                        delay(900);
                    }
                    break;
                case 12:
                    if (uiConfirmDialog("Format LittleFS", "Erase ALL study files?")) {
                        LittleFS.format();
                        LittleFS.begin(true);
                        LittleFS.mkdir("/formulas");
                        uiDrawMessage("LittleFS", "All files erased!", "", COL_YELLOW);
                        delay(900);
                    }
                    break;
            }
            redraw = true;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}
