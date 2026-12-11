#include "settings_app.h"
#include "hal.h"
#include "ui.h"
#include "wifi_ota.h"
#include "ai_app.h"
#include "imu.h"
#include "radar_app.h"
#include <WiFi.h>

static void runCustomColorsMenu() {
    int sel = 0;
    const int COUNT = 6;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            gfx->fillScreen(bgMain);
            uiDrawHeader("UI Colors");

            int top = (sel >= 5) ? (sel - 4) : 0;
            for (int i = 0; i < 5 && (top + i) < COUNT; i++) {
                int idx = top + i;
                int y = BODY_Y + 2 + i * 11;
                bool act = (idx == sel);
                uint16_t bg = act ? uiPrimary() : bgMain;
                uint16_t fg = act ? uiContrastOn(bg) : uiText();
                gfx->fillRect(2, y, SCREEN_W - 4, 10, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(4, y + 1);

                uint16_t swatch = COL_BLACK;
                bool hasSwatch = false;
                char line[28];

                switch (idx) {
                    case 0:
                        snprintf(line, sizeof(line), "Preset: %s",
                            cfg.useCustomColors ? "Custom" : THEMES[cfg.themeIdx].name);
                        swatch = uiPrimary(); hasSwatch = true;
                        break;
                    case 1:
                        snprintf(line, sizeof(line), "Primary: %s", COLOR_PALETTE[cfg.colPrimaryIdx].name);
                        swatch = COLOR_PALETTE[cfg.colPrimaryIdx].rgb565; hasSwatch = true;
                        break;
                    case 2:
                        snprintf(line, sizeof(line), "Second: %s", COLOR_PALETTE[cfg.colSecondaryIdx].name);
                        swatch = COLOR_PALETTE[cfg.colSecondaryIdx].rgb565; hasSwatch = true;
                        break;
                    case 3:
                        snprintf(line, sizeof(line), "Font: %s", COLOR_PALETTE[cfg.colTextIdx].name);
                        swatch = COLOR_PALETTE[cfg.colTextIdx].rgb565; hasSwatch = true;
                        break;
                    case 4:
                        snprintf(line, sizeof(line), "Backgnd: %s", COLOR_PALETTE[cfg.colBgIdx].name);
                        swatch = COLOR_PALETTE[cfg.colBgIdx].rgb565; hasSwatch = true;
                        break;
                    default:
                        snprintf(line, sizeof(line), "< Back");
                        break;
                }
                gfx->print(line);
                if (hasSwatch) {
                    gfx->fillRect(SCREEN_W - 18, y + 1, 12, 8, swatch);
                    gfx->drawRect(SCREEN_W - 18, y + 1, 12, 8, act ? fg : COL_GRAY);
                }
            }
            uiDrawFooter("A:Cycle B:Dn H-C:Back");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) { sel = (sel + 1) % COUNT; redraw = true; }
        else if (ev == BTN_C_SHORT) { sel = (sel + COUNT - 1) % COUNT; redraw = true; }
        else if (ev == BTN_C_LONG) return;
        else if (ev == BTN_A_SHORT) {
            halBeep(1500, 15);
            if (sel == 0) {
                cfg.useCustomColors = false;
                cfg.themeIdx = (cfg.themeIdx + 1) % THEME_COUNT;
            } else if (sel == 1) {
                cfg.useCustomColors = true;
                cfg.colPrimaryIdx = (cfg.colPrimaryIdx + 1) % PALETTE_COUNT;
            } else if (sel == 2) {
                cfg.useCustomColors = true;
                cfg.colSecondaryIdx = (cfg.colSecondaryIdx + 1) % PALETTE_COUNT;
            } else if (sel == 3) {
                cfg.useCustomColors = true;
                cfg.colTextIdx = (cfg.colTextIdx + 1) % PALETTE_COUNT;
                if (cfg.colTextIdx == cfg.colBgIdx) cfg.colTextIdx = (cfg.colTextIdx + 1) % PALETTE_COUNT;
            } else if (sel == 4) {
                cfg.useCustomColors = true;
                cfg.colBgIdx = (cfg.colBgIdx + 1) % PALETTE_COUNT;
                if (cfg.colBgIdx == cfg.colTextIdx) cfg.colBgIdx = (cfg.colBgIdx + 1) % PALETTE_COUNT;
            } else {
                return;
            }
            settingsSave();
            redraw = true;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}

static void runImuSettingsMenu() {
    static const uint8_t TILT_OPTS[4] = { 15, 22, 30, 40 };
    static const int COUNT = 11;

    int sel = 0;
    int top = 0;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            gfx->fillScreen(bgMain);
            uiDrawHeader("MPU6886 IMU");

            const int VISIBLE = 5;
            if (sel < top) top = sel;
            if (sel >= top + VISIBLE) top = sel - VISIBLE + 1;

            for (int i = 0; i < VISIBLE && (top + i) < COUNT; i++) {
                int idx = top + i;
                int y = BODY_Y + 2 + i * 11;
                bool act = (idx == sel);
                uint16_t bg = act ? uiPrimary() : bgMain;
                uint16_t fg = act ? uiContrastOn(bg) : uiText();
                gfx->fillRect(2, y, SCREEN_W - 4, 10, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(4, y + 1);

                char line[30];
                switch (idx) {
                    case 0: snprintf(line, sizeof(line), "Calibrate All (Wizard)>"); break;
                    case 1: snprintf(line, sizeof(line), "Calibrate Center"); break;
                    case 2: snprintf(line, sizeof(line), "Calibrate Forward"); break;
                    case 3: snprintf(line, sizeof(line), "Calibrate Backward"); break;
                    case 4: snprintf(line, sizeof(line), "Calibrate Left"); break;
                    case 5: snprintf(line, sizeof(line), "Calibrate Up (Z-Axis)"); break;
                    case 6: snprintf(line, sizeof(line), "Live IMU Test >"); break;
                    case 7: snprintf(line, sizeof(line), "Tilt Angle: %u deg", cfg.imuTiltThresh); break;
                    case 8: snprintf(line, sizeof(line), "Mouse Speed: %ux", cfg.airMouseSpeed); break;
                    case 9: snprintf(line, sizeof(line), "Reset IMU Defaults"); break;
                    default: snprintf(line, sizeof(line), "< Back"); break;
                }
                gfx->print(line);
            }
            uiDrawFooter("A:Run/Cycle H-C:Back");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) { sel = (sel + 1) % COUNT; redraw = true; }
        else if (ev == BTN_C_SHORT) { sel = (sel + COUNT - 1) % COUNT; redraw = true; }
        else if (ev == BTN_C_LONG) return;
        else if (ev == BTN_A_SHORT) {
            halBeep(1500, 15);
            switch (sel) {
                case 0: imuRunCalibrateWizard(); break;
                case 1: imuRunCalibrateStep(CAL_CENTER); break;
                case 2: imuRunCalibrateStep(CAL_FORWARD); break;
                case 3: imuRunCalibrateStep(CAL_BACKWARD); break;
                case 4: imuRunCalibrateStep(CAL_LEFT); break;
                case 5: imuRunCalibrateStep(CAL_UP); break;
                case 6: imuRunLiveTest(); break;
                case 7: {
                    int next = 0;
                    for (int k = 0; k < 4; k++) {
                        if (TILT_OPTS[k] > cfg.imuTiltThresh) { next = k; break; }
                    }
                    cfg.imuTiltThresh = TILT_OPTS[next];
                    settingsSaveImu();
                    break;
                }
                case 8:
                    cfg.airMouseSpeed = (cfg.airMouseSpeed % 4) + 1;
                    settingsSaveImu();
                    break;
                case 9:
                    settingsResetImu();
                    uiDrawMessage("MPU6886 IMU", "Defaults restored!", "", COL_GREEN);
                    delay(750);
                    break;
                default:
                    return;
            }
            redraw = true;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}

static void runRadarSettingsMenu() {
    static const uint8_t PIN_OPTS[5] = { 32, 33, 25, 26, 36 };
    static const uint16_t CD_OPTS[4] = { 500, 1500, 3000, 5000 };
    static const int COUNT = 10;

    int sel = 0;
    int top = 0;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            gfx->fillScreen(bgMain);
            uiDrawHeader("60GHz Radar");

            const int VISIBLE = 5;
            if (sel < top) top = sel;
            if (sel >= top + VISIBLE) top = sel - VISIBLE + 1;

            for (int i = 0; i < VISIBLE && (top + i) < COUNT; i++) {
                int idx = top + i;
                int y = BODY_Y + 2 + i * 11;
                bool act = (idx == sel);
                uint16_t bg = act ? uiPrimary() : bgMain;
                uint16_t fg = act ? uiContrastOn(bg) : uiText();
                gfx->fillRect(2, y, SCREEN_W - 4, 10, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(4, y + 1);

                char line[30];
                switch (idx) {
                    case 0: snprintf(line, sizeof(line), "Radar Sensing: %s", cfg.radarEnabled ? "ON" : "OFF"); break;
                    case 1: snprintf(line, sizeof(line), "Calibrate Radar >"); break;
                    case 2: snprintf(line, sizeof(line), "Trigger: %s", radarTrigModeName(cfg.radarTrigMode)); break;
                    case 3: snprintf(line, sizeof(line), "TD Pin: GPIO %u", cfg.radarTdPin); break;
                    case 4: snprintf(line, sizeof(line), "PD Pin: GPIO %u", cfg.radarPdPin); break;
                    case 5: snprintf(line, sizeof(line), "Polarity: %s", cfg.radarActiveLow ? "Active LOW" : "Active HIGH"); break;
                    case 6: snprintf(line, sizeof(line), "Invert Dir: %s", cfg.radarInvertDir ? "YES" : "NO"); break;
                    case 7: snprintf(line, sizeof(line), "Cooldown: %ums", cfg.radarCooldownMs); break;
                    case 8: snprintf(line, sizeof(line), "Auto-Wake: %s", cfg.radarAutoWake ? "ON" : "OFF"); break;
                    default: snprintf(line, sizeof(line), "< Back"); break;
                }
                gfx->print(line);
            }
            uiDrawFooter("A:Toggle/Cal H-C:Back");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) { sel = (sel + 1) % COUNT; redraw = true; }
        else if (ev == BTN_C_SHORT) { sel = (sel + COUNT - 1) % COUNT; redraw = true; }
        else if (ev == BTN_C_LONG) return;
        else if (ev == BTN_A_SHORT) {
            halBeep(1500, 15);
            switch (sel) {
                case 0:
                    cfg.radarEnabled = !cfg.radarEnabled;
                    if (cfg.radarEnabled) radarInit();
                    break;
                case 1:
                    radarRunCalibrate();
                    break;
                case 2:
                    cfg.radarTrigMode = (cfg.radarTrigMode + 1) % 4;
                    break;
                case 3: {
                    int n = 0;
                    for (int k = 0; k < 5; k++) {
                        if (PIN_OPTS[k] == cfg.radarTdPin) { n = (k + 1) % 5; break; }
                    }
                    cfg.radarTdPin = PIN_OPTS[n];
                    radarInit();
                    break;
                }
                case 4: {
                    int n = 0;
                    for (int k = 0; k < 5; k++) {
                        if (PIN_OPTS[k] == cfg.radarPdPin) { n = (k + 1) % 5; break; }
                    }
                    cfg.radarPdPin = PIN_OPTS[n];
                    radarInit();
                    break;
                }
                case 5:
                    cfg.radarActiveLow = !cfg.radarActiveLow;
                    break;
                case 6:
                    cfg.radarInvertDir = !cfg.radarInvertDir;
                    break;
                case 7: {
                    int n = 0;
                    for (int k = 0; k < 4; k++) {
                        if (CD_OPTS[k] == cfg.radarCooldownMs) { n = (k + 1) % 4; break; }
                    }
                    cfg.radarCooldownMs = CD_OPTS[n];
                    break;
                }
                case 8:
                    cfg.radarAutoWake = !cfg.radarAutoWake;
                    break;
                default:
                    return;
            }
            settingsSaveRadar();
            redraw = true;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}

static void runMicSettingsMenu() {
    static const uint8_t GAIN_OPTS[7]   = { 2, 4, 8, 12, 16, 24, 32 };
    static const uint8_t CLK_OPTS[5]    = { 0, 25, 26, 32, 33 };
    static const uint8_t DATA_OPTS[6]   = { 34, 36, 26, 25, 32, 33 };
    static const uint16_t GATE_OPTS[5]  = { 0, 300, 600, 1200, 2000 };
    static const char* CH_NAMES[3]      = { "Auto", "Slot0(L)", "Slot1(R)" };
    static const int COUNT = 8;

    int sel = 0;
    int top = 0;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            gfx->fillScreen(bgMain);
            uiDrawHeader("Microphone");

            const int VISIBLE = 5;
            if (sel < top) top = sel;
            if (sel >= top + VISIBLE) top = sel - VISIBLE + 1;

            for (int i = 0; i < VISIBLE && (top + i) < COUNT; i++) {
                int idx = top + i;
                int y = BODY_Y + 2 + i * 11;
                bool act = (idx == sel);
                uint16_t bg = act ? uiPrimary() : bgMain;
                uint16_t fg = act ? uiContrastOn(bg) : uiText();
                gfx->fillRect(2, y, SCREEN_W - 4, 10, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(4, y + 1);

                char line[30];
                switch (idx) {
                    case 0: snprintf(line, sizeof(line), "Live Mic Test (VU) >"); break;
                    case 1: snprintf(line, sizeof(line), "Mic Gain: %ux", cfg.micGain); break;
                    case 2: snprintf(line, sizeof(line), "Channel: %s", CH_NAMES[cfg.micChannel % 3]); break;
                    case 3: snprintf(line, sizeof(line), "PDM Rate: %s", cfg.micDsr16 ? "16S (2MHz)" : "8S (1MHz)"); break;
                    case 4: snprintf(line, sizeof(line), "CLK Pin: GPIO %u", cfg.micClkPin); break;
                    case 5: snprintf(line, sizeof(line), "DATA Pin: GPIO %u", cfg.micDataPin); break;
                    case 6:
                        if (cfg.micMinPeak == 0) snprintf(line, sizeof(line), "Silence Gate: OFF");
                        else snprintf(line, sizeof(line), "Silence Gate: %u", cfg.micMinPeak);
                        break;
                    default: snprintf(line, sizeof(line), "< Back"); break;
                }
                gfx->print(line);
            }
            uiDrawFooter("A:Cycle/Test H-C:Back");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) { sel = (sel + 1) % COUNT; redraw = true; }
        else if (ev == BTN_C_SHORT) { sel = (sel + COUNT - 1) % COUNT; redraw = true; }
        else if (ev == BTN_C_LONG) return;
        else if (ev == BTN_A_SHORT) {
            halBeep(1500, 15);
            switch (sel) {
                case 0:
                    appAiMicTest();
                    break;
                case 1: {
                    int next = 0;
                    for (int k = 0; k < 7; k++) {
                        if (GAIN_OPTS[k] > cfg.micGain) { next = k; break; }
                    }
                    cfg.micGain = GAIN_OPTS[next];
                    settingsSave();
                    break;
                }
                case 2:
                    cfg.micChannel = (cfg.micChannel + 1) % 3;
                    settingsSave();
                    break;
                case 3:
                    cfg.micDsr16 = !cfg.micDsr16;
                    settingsSave();
                    break;
                case 4: {
                    int next = 0;
                    for (int k = 0; k < 5; k++) {
                        if (CLK_OPTS[k] == cfg.micClkPin) { next = (k + 1) % 5; break; }
                    }
                    cfg.micClkPin = CLK_OPTS[next];
                    settingsSave();
                    break;
                }
                case 5: {
                    int next = 0;
                    for (int k = 0; k < 6; k++) {
                        if (DATA_OPTS[k] == cfg.micDataPin) { next = (k + 1) % 6; break; }
                    }
                    cfg.micDataPin = DATA_OPTS[next];
                    settingsSave();
                    break;
                }
                case 6: {
                    int next = 0;
                    for (int k = 0; k < 5; k++) {
                        if (GATE_OPTS[k] == cfg.micMinPeak) { next = (k + 1) % 5; break; }
                    }
                    cfg.micMinPeak = GATE_OPTS[next];
                    settingsSave();
                    break;
                }
                default:
                    return;
            }
            redraw = true;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}

static void runTimeUtcMenu() {
    int sel = 0;
    const int COUNT = 3;
    bool redraw = true;
    uint32_t lastTick = 0;

    while (true) {
        if (millis() - lastTick > 1000) {
            lastTick = millis();
            redraw = true;
        }
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            gfx->fillScreen(bgMain);
            uiDrawHeader("Time & UTC");

            struct tm t;
            gfx->setTextSize(1);
            gfx->setTextColor(uiPrimary(), bgMain);
            gfx->setCursor(6, BODY_Y + 3);
            if (rtcGetLocalTime(&t)) {
                gfx->printf("Now: %02d:%02d:%02d  %02d/%02d/%02d",
                    t.tm_hour, t.tm_min, t.tm_sec, t.tm_mday, t.tm_mon + 1, (t.tm_year + 1900) % 100);
            } else {
                gfx->print("RTC: Not synced yet");
            }

            String utcLbl = "Zone: " + rtcFormatUtcOffset(cfg.utcOffsetMin);
            const char* items[3] = { utcLbl.c_str(), "Sync Wi-Fi Time Now", "< Back" };
            for (int i = 0; i < COUNT; i++) {
                int y = BODY_Y + 17 + i * 13;
                bool act = (i == sel);
                uint16_t bg = act ? uiPrimary() : bgMain;
                uint16_t fg = act ? uiContrastOn(bg) : uiText();
                gfx->fillRoundRect(4, y, SCREEN_W - 8, 11, 2, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(8, y + 2);
                gfx->print(items[i]);
            }
            uiDrawFooter("A:Set/Sync B:Dn H-C:Ex");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) { sel = (sel + 1) % COUNT; redraw = true; }
        else if (ev == BTN_C_SHORT) { sel = (sel + COUNT - 1) % COUNT; redraw = true; }
        else if (ev == BTN_C_LONG) return;
        else if (ev == BTN_A_SHORT) {
            halBeep(1500, 18);
            if (sel == 0) {
                cfg.utcOffsetMin += 30;
                if (cfg.utcOffsetMin > 840) cfg.utcOffsetMin = -720;
                settingsSave();
                redraw = true;
            } else if (sel == 1) {
                bool ok = false;
                if (WiFi.status() == WL_CONNECTED) {
                    uiDrawMessage("NTP Sync", "Syncing UTC time...", "Writing BM8563 RTC", uiPrimary());
                    ok = rtcSyncNTP(5000);
                } else if (cfg.wifiSsid.length() > 0) {
                    uiDrawMessage("NTP Sync", "Connecting Wi-Fi...", cfg.wifiSsid.c_str(), uiPrimary());
                    WiFi.mode(WIFI_STA);
                    WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
                    uint32_t st = millis();
                    while (WiFi.status() != WL_CONNECTED && (millis() - st) < 10000) delay(150);
                    if (WiFi.status() == WL_CONNECTED) ok = rtcSyncNTP(5000);
                } else {
                    if (wifiScanAndPick()) ok = rtcHasValidTime();
                }
                uiDrawMessage("Time Sync", ok ? "RTC Time Synced!" : "Sync Failed!",
                              ok ? rtcFormatUtcOffset(cfg.utcOffsetMin).c_str() : "Check Wi-Fi",
                              ok ? COL_GREEN : COL_RED);
                delay(1000);
                redraw = true;
            } else {
                return;
            }
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}

void appSettingsRun() {
    static const uint16_t SLEEP_OPTS[5] = { 0, 30, 60, 180, 300 };
    static const int ITEM_COUNT = 20;

    int sel = 0;
    int top = 0;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            gfx->fillScreen(bgMain);
            uiDrawHeader("Settings");

            const int VISIBLE = 5;
            if (sel < top) top = sel;
            if (sel >= top + VISIBLE) top = sel - VISIBLE + 1;

            for (int i = 0; i < VISIBLE && (top + i) < ITEM_COUNT; i++) {
                int idx = top + i;
                int y = BODY_Y + 2 + i * 11;
                bool act = (idx == sel);
                uint16_t bg = act ? uiPrimary() : bgMain;
                uint16_t fg = act ? uiContrastOn(bg) : uiText();

                gfx->fillRect(2, y, SCREEN_W - 4, 10, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(4, y + 1);

                char line[32];
                switch (idx) {
                    case 0:  snprintf(line, sizeof(line), "Brightness: %u%%", cfg.brightness); break;
                    case 1:  snprintf(line, sizeof(line), "UI Colors >"); break;
                    case 2:  snprintf(line, sizeof(line), "MPU6886 IMU >"); break;
                    case 3:  snprintf(line, sizeof(line), "60GHz Radar >"); break;
                    case 4:  snprintf(line, sizeof(line), "Microphone >"); break;
                    case 5:  snprintf(line, sizeof(line), "Time & UTC (%s)", rtcFormatUtcOffset(cfg.utcOffsetMin).substring(3).c_str()); break;
                    case 6:  snprintf(line, sizeof(line), "Keys: %s", cfg.kbGridMode ? "2D (B-H C-V)" : "1D (Linear)"); break;
                    case 7: {
                        const char* im = (cfg.idleMode == IDLE_SCREEN_SAVER) ? "Saver" :
                                         (cfg.idleMode == IDLE_POCKET_LOCK ? "Lock" : "Sleep");
                        snprintf(line, sizeof(line), "Idle Mode: %s", im);
                        break;
                    }
                    case 8:
                        if (cfg.sleepSec == 0) snprintf(line, sizeof(line), "Auto-Sleep: OFF");
                        else snprintf(line, sizeof(line), "Auto-Sleep: %us", cfg.sleepSec);
                        break;
                    case 9:  snprintf(line, sizeof(line), "Start Screen Saver"); break;
                    case 10: snprintf(line, sizeof(line), "Lock Screen Now"); break;
                    case 11: snprintf(line, sizeof(line), "Auto FW Update: %s", cfg.autoOtaUpdate ? "ON" : "OFF"); break;
                    case 12: snprintf(line, sizeof(line), "Boot Wi-Fi Ask: %s", cfg.bootWifiAsk ? "ON" : "OFF"); break;
                    case 13: snprintf(line, sizeof(line), "Buzzer Sound: %s", cfg.buzzerOn ? "ON" : "OFF"); break;
                    case 14: snprintf(line, sizeof(line), "Change Wi-Fi"); break;
                    case 15: snprintf(line, sizeof(line), "Forget Wi-Fi (Safe)"); break;
                    case 16: snprintf(line, sizeof(line), "Reboot Device"); break;
                    case 17: snprintf(line, sizeof(line), "Power Off"); break;
                    case 18: snprintf(line, sizeof(line), "Reset Settings Only"); break;
                    case 19: snprintf(line, sizeof(line), "Format Study Files"); break;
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
                case 0:
                    cfg.brightness = (cfg.brightness >= 100) ? 10 : ((cfg.brightness / 10) * 10 + 10);
                    halSetBrightness(cfg.brightness);
                    settingsSave();
                    break;
                case 1:
                    runCustomColorsMenu();
                    break;
                case 2:
                    runImuSettingsMenu();
                    break;
                case 3:
                    runRadarSettingsMenu();
                    break;
                case 4:
                    runMicSettingsMenu();
                    break;
                case 5:
                    runTimeUtcMenu();
                    break;
                case 6:
                    cfg.kbGridMode = !cfg.kbGridMode;
                    settingsSave();
                    break;
                case 7:
                    cfg.idleMode = (cfg.idleMode + 1) % 3;
                    settingsSave();
                    break;
                case 8: {
                    int next = 0;
                    for (int k = 0; k < 5; k++) {
                        if (SLEEP_OPTS[k] == cfg.sleepSec) { next = (k + 1) % 5; break; }
                    }
                    cfg.sleepSec = SLEEP_OPTS[next];
                    settingsSave();
                    break;
                }
                case 9:
                    halEnterScreenSaver(false);
                    break;
                case 10:
                    halEnterPocketLock();
                    break;
                case 11:
                    cfg.autoOtaUpdate = !cfg.autoOtaUpdate;
                    settingsSave();
                    break;
                case 12:
                    cfg.bootWifiAsk = !cfg.bootWifiAsk;
                    settingsSave();
                    break;
                case 13:
                    cfg.buzzerOn = !cfg.buzzerOn;
                    settingsSave();
                    break;
                case 14:
                    wifiScanAndPick();
                    break;
                case 15:
                    if (uiConfirmDialog("Forget Wi-Fi", "Clear saved Wi-Fi?")) {
                        settingsClearWifi();
                        WiFi.disconnect(true);
                        uiDrawMessage("Wi-Fi", "Wi-Fi cleared!", "Study files safe.", COL_GREEN);
                        delay(900);
                    }
                    break;
                case 16:
                    ESP.restart();
                    break;
                case 17:
                    halPowerOff();
                    break;
                case 18:
                    if (uiConfirmDialog("Reset Config", "Reset UI, IMU & Wi-Fi?")) {
                        settingsResetDefaults();
                        uiDrawMessage("Settings", "Defaults restored!", "Study files safe.", COL_GREEN);
                        delay(900);
                    }
                    break;
                case 19:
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
