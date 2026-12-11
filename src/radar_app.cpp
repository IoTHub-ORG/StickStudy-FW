#include "radar_app.h"
#include "hal.h"
#include "ui.h"
#include "pomodoro_app.h"
#include "ai_app.h"
#include "routine_app.h"
#include "files_app.h"
#include <WiFi.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <BLEHIDDevice.h>
#include <HIDTypes.h>

#define RADAR_LED_PIN 19

static bool s_radarReady = false;
static bool s_prevTarget = false;
static uint32_t s_lastTriggerMs = 0;
static uint32_t s_firstWaveMs = 0;
static bool s_isDimmed = false;
static uint32_t s_triggerCount = 0;

// =============================================================================
// BLE HID Composite Device (Mouse Wheel + Consumer Media Keys) for BT Actions
// =============================================================================
static bool s_rBleConnected = false;

class RadarBleCb : public BLEServerCallbacks {
    void onConnect(BLEServer* pServer) override {
        (void)pServer;
        s_rBleConnected = true;
    }
    void onDisconnect(BLEServer* pServer) override {
        s_rBleConnected = false;
        pServer->getAdvertising()->start();
    }
};

static const uint8_t RADAR_HID_MAP[] = {
    // Report ID 1: Relative Mouse (for Scroll Down)
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x01,
    0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x05, 0x81, 0x03,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x03, 0x81, 0x06,
    0xC0, 0xC0,

    // Report ID 2: Consumer Control (Play/Pause, Next, Prev, Vol+, Vol-)
    0x05, 0x0C,        // Usage Page (Consumer)
    0x09, 0x01,        // Usage (Consumer Control)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x02,        //   Report ID (2)
    0x15, 0x00,        //   Logical Minimum (0)
    0x26, 0xFF, 0x03,  //   Logical Maximum (1023)
    0x19, 0x00,        //   Usage Minimum (0)
    0x2A, 0xFF, 0x03,  //   Usage Maximum (1023)
    0x75, 0x10,        //   Report Size (16)
    0x95, 0x01,        //   Report Count (1)
    0x81, 0x00,        //   Input (Data,Array,Abs)
    0xC0               // End Collection
};

static const char* ACTION_NAMES[RACT_COUNT] = {
    "1. Wake Screen",
    "2. Open Clock/Saver",
    "3. Chime Beep",
    "4. Sentry Alarm",
    "5. Start Stopwatch",
    "6. Focus (Pomodoro)",
    "7. Open AI Tutor",
    "8. Open Routine",
    "9. Open Files",
    "10. Pocket Lock",
    "11. Toggle Dim",
    "12. Flash LED (G19)",
    "13. BT: Play/Pause",
    "14. BT: Next Track",
    "15. BT: Prev Track",
    "16. BT: Vol Up",
    "17. BT: Vol Down",
    "18. BT: Scroll Down"
};

static const char* TRIG_NAMES[4] = {
    "Any Motion",
    "Approach Only",
    "Depart Only",
    "Double Wave"
};

const char* radarActionName(uint8_t act) {
    if (act >= RACT_COUNT) return ACTION_NAMES[0];
    return ACTION_NAMES[act];
}

const char* radarTrigModeName(uint8_t mode) {
    if (mode > 3) return TRIG_NAMES[0];
    return TRIG_NAMES[mode];
}

bool radarActionNeedsBle(uint8_t act) {
    return (act >= RACT_BT_PLAY_PAUSE && act <= RACT_BT_SCROLL_DOWN);
}

// =============================================================================
// Hardware Pin Init & Digital Read (BGT60LTR11AIP Standalone TD & PD Pins)
// =============================================================================
void radarInit() {
    pinMode(cfg.radarTdPin, INPUT_PULLUP);
    pinMode(cfg.radarPdPin, INPUT_PULLUP);
    pinMode(RADAR_LED_PIN, OUTPUT);
    digitalWrite(RADAR_LED_PIN, LOW);
    s_radarReady = true;
    s_prevTarget = false;
}

RadarState radarRead() {
    if (!s_radarReady) radarInit();
    int rawTd = digitalRead(cfg.radarTdPin);
    int rawPd = digitalRead(cfg.radarPdPin);

    RadarState st;
    st.target = cfg.radarActiveLow ? (rawTd == LOW) : (rawTd == HIGH);
    // Standard Infineon shield: PD LOW = approaching, HIGH = departing
    bool rawApproach = (rawPd == LOW);
    st.approaching = cfg.radarInvertDir ? !rawApproach : rawApproach;
    return st;
}

// Edge-triggered detector with cooldown & double-wave filter
static bool checkRadarTrigger(RadarState& outState) {
    outState = radarRead();
    uint32_t now = millis();

    bool risingEdge = (outState.target && !s_prevTarget);
    s_prevTarget = outState.target;

    if (!risingEdge) return false;
    if ((now - s_lastTriggerMs) < cfg.radarCooldownMs) return false;

    if (cfg.radarTrigMode == RADAR_TRIG_APPROACH && !outState.approaching) return false;
    if (cfg.radarTrigMode == RADAR_TRIG_DEPART   &&  outState.approaching) return false;

    if (cfg.radarTrigMode == RADAR_TRIG_DOUBLE) {
        if (s_firstWaveMs == 0 || (now - s_firstWaveMs) > 1500) {
            s_firstWaveMs = now;
            halBeep(1100, 12); // Subtle feedback for wave 1 of 2
            return false;
        }
        s_firstWaveMs = 0;
    }

    s_lastTriggerMs = now;
    s_triggerCount++;
    return true;
}

// =============================================================================
// Built-in Actions: Stopwatch & Sentry Alarm
// =============================================================================
static void runRadarStopwatch() {
    bool running = true;
    uint32_t startMs = millis();
    uint32_t elapsed = 0;
    uint32_t lastDraw = 0;

    halBeep(1800, 30);
    while (true) {
        uint32_t now = millis();
        uint32_t shown = running ? (elapsed + (now - startMs)) : elapsed;

        if (now - lastDraw >= 50) {
            lastDraw = now;
            uint16_t bgMain = uiBg();
            uint16_t prim   = uiPrimary();
            gfx->fillScreen(bgMain);
            uiDrawHeader("Radar Stopwatch");

            uint32_t mins = shown / 60000UL;
            uint32_t secs = (shown / 1000UL) % 60UL;
            uint32_t cs   = (shown % 1000UL) / 10UL;

            char buf[16];
            snprintf(buf, sizeof(buf), "%02lu:%02lu.%02lu",
                     (unsigned long)mins, (unsigned long)secs, (unsigned long)cs);
            gfx->setTextSize(2);
            gfx->setTextColor(running ? prim : COL_YELLOW, bgMain);
            gfx->setCursor(16, 26);
            gfx->print(buf);

            gfx->setTextSize(1);
            gfx->setTextColor(COL_GRAY, bgMain);
            gfx->setCursor(24, 50);
            gfx->print(running ? "Wave/A:Pause" : "Wave/A:Resume");
            uiDrawFooter("A:Run/Stop B:Zero H-C:Ex");
        }

        RadarState st;
        if (checkRadarTrigger(st)) {
            if (running) { elapsed += (millis() - startMs); running = false; halBeep(1200, 20); }
            else { startMs = millis(); running = true; halBeep(1800, 20); }
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_A_SHORT) {
            if (running) { elapsed += (millis() - startMs); running = false; halBeep(1200, 20); }
            else { startMs = millis(); running = true; halBeep(1800, 20); }
        } else if (ev == BTN_B_SHORT) {
            elapsed = 0;
            startMs = millis();
            halBeep(1500, 15);
        } else if (ev == BTN_C_LONG || ev == BTN_C_SHORT) {
            return;
        }
        delay(12);
    }
}

static void runSentryAlarm() {
    g_sleepInhibit = true;
    halSetBrightness(100);

    struct tm t;
    String stamp = "Unknown Time";
    if (rtcGetLocalTime(&t)) {
        char tb[24];
        snprintf(tb, sizeof(tb), "%02d:%02d:%02d %02d/%02d",
                 t.tm_hour, t.tm_min, t.tm_sec, t.tm_mday, t.tm_mon + 1);
        stamp = String(tb);
    }
    File f = LittleFS.open("/radar_log.txt", "a");
    if (f) {
        f.println("MOTION ALERT @ " + stamp);
        f.close();
    }

    uint32_t holdStart = 0;
    bool flash = false;
    uint32_t lastToggle = 0;

    while (true) {
        uint32_t now = millis();
        if (now - lastToggle >= 180) {
            lastToggle = now;
            flash = !flash;
            digitalWrite(RADAR_LED_PIN, flash ? HIGH : LOW);
            uint16_t bg = flash ? COL_RED : COL_BLACK;
            uint16_t fg = flash ? COL_WHITE : COL_RED;
            gfx->fillScreen(bg);
            gfx->setTextSize(2);
            gfx->setTextColor(fg, bg);
            gfx->setCursor(16, 14);
            gfx->print("INTRUSION!");
            gfx->setTextSize(1);
            gfx->setCursor(18, 38);
            gfx->print(stamp);
            gfx->setCursor(20, 56);
            gfx->print("Hold Btn A to Disarm");
            if (cfg.buzzerOn) ledcWriteTone(LEDC_CH_BUZ, flash ? 2400 : 1650);
        }

        if (digitalRead(PIN_BTN_A) == LOW) {
            if (holdStart == 0) holdStart = now;
            if (now - holdStart >= 700) {
                ledcWriteTone(LEDC_CH_BUZ, 0);
                digitalWrite(RADAR_LED_PIN, LOW);
                while (digitalRead(PIN_BTN_A) == LOW) delay(10);
                break;
            }
        } else {
            holdStart = 0;
        }
        delay(15);
    }

    halSetBrightness(cfg.brightness);
    g_sleepInhibit = false;
    halResetIdleTimer();
}

static void sendConsumerKey(BLECharacteristic* consChar, uint16_t usageCode) {
    if (!s_rBleConnected || !consChar) return;
    uint8_t down[2] = { (uint8_t)(usageCode & 0xFF), (uint8_t)((usageCode >> 8) & 0xFF) };
    uint8_t up[2]   = { 0, 0 };
    consChar->setValue(down, 2);
    consChar->notify();
    delay(25);
    consChar->setValue(up, 2);
    consChar->notify();
}

static void executeRadarAction(uint8_t act, BLECharacteristic* mouseChar, BLECharacteristic* consChar) {
    halResetIdleTimer();

    switch (act) {
        case RACT_WAKE_ONLY:
            halSetBrightness(cfg.brightness);
            halBeep(1500, 15);
            break;
        case RACT_CLOCK_SAVER:
            halEnterScreenSaver(false);
            break;
        case RACT_CHIME_BEEP:
            halBeep(1600, 45);
            delay(35);
            halBeep(2100, 60);
            break;
        case RACT_SENTRY_ALARM:
            runSentryAlarm();
            break;
        case RACT_STOPWATCH:
            runRadarStopwatch();
            break;
        case RACT_FOCUS_POMODORO:
            appPomodoroRun();
            break;
        case RACT_OPEN_AI:
            appAiRun();
            break;
        case RACT_OPEN_ROUTINE:
            appRoutineRun();
            break;
        case RACT_OPEN_FILES:
            appFilesRun();
            break;
        case RACT_POCKET_LOCK:
            halEnterPocketLock();
            break;
        case RACT_TOGGLE_DIM:
            s_isDimmed = !s_isDimmed;
            halSetBrightness(s_isDimmed ? 15 : cfg.brightness);
            halBeep(s_isDimmed ? 900 : 1700, 20);
            break;
        case RACT_FLASH_LED:
            for (int i = 0; i < 3; i++) {
                digitalWrite(RADAR_LED_PIN, HIGH);
                halBeep(1900, 25);
                delay(70);
                digitalWrite(RADAR_LED_PIN, LOW);
                delay(70);
            }
            break;
        case RACT_BT_PLAY_PAUSE:
            sendConsumerKey(consChar, 0x00CD);
            halBeep(1800, 18);
            break;
        case RACT_BT_NEXT_TRACK:
            sendConsumerKey(consChar, 0x00B5);
            halBeep(2000, 18);
            break;
        case RACT_BT_PREV_TRACK:
            sendConsumerKey(consChar, 0x00B6);
            halBeep(1400, 18);
            break;
        case RACT_BT_VOL_UP:
            sendConsumerKey(consChar, 0x00E9);
            halBeep(1900, 12);
            break;
        case RACT_BT_VOL_DOWN:
            sendConsumerKey(consChar, 0x00EA);
            halBeep(1200, 12);
            break;
        case RACT_BT_SCROLL_DOWN:
            if (s_rBleConnected && mouseChar) {
                uint8_t rep[4] = { 0, 0, 0, (uint8_t)((int8_t)-5) };
                mouseChar->setValue(rep, 4);
                mouseChar->notify();
                halBeep(1600, 12);
            }
            break;
        default:
            break;
    }
}

// =============================================================================
// Background Radar Poller (called from main.cpp loop() when enabled)
// =============================================================================
bool radarPollBackground() {
    if (!cfg.radarEnabled) return false;
    RadarState st;
    if (!checkRadarTrigger(st)) return false;

    if (cfg.radarAutoWake) {
        halResetIdleTimer();
        halSetBrightness(cfg.brightness);
    }

    if (radarActionNeedsBle(cfg.radarAction)) {
        appRadarRun();
    } else {
        executeRadarAction(cfg.radarAction, nullptr, nullptr);
    }
    return true;
}

// =============================================================================
// Interactive 2-Step Calibration Wizard (Settings -> 60GHz Radar)
// =============================================================================
void radarRunCalibrate() {
    radarInit();
    uint16_t bgMain = uiBg();
    uint16_t prim   = uiPrimary();

    // Step 1: Detect idle state (no movement in front of radar)
    gfx->fillScreen(bgMain);
    uiDrawHeader("Radar Cal 1/2");
    gfx->setTextSize(1);
    gfx->setTextColor(uiText(), bgMain);
    gfx->setCursor(6, 17);
    gfx->print("Step back / keep clear");
    gfx->setTextColor(prim, bgMain);
    gfx->setCursor(6, 29);
    gfx->print("Press A to sample idle");
    uiDrawFooter("A:Sample Idle  C:Cancel");

    while (true) {
        int rTd = digitalRead(cfg.radarTdPin);
        int rPd = digitalRead(cfg.radarPdPin);
        gfx->fillRect(6, 46, 148, 16, bgMain);
        gfx->setTextColor(COL_GRAY, bgMain);
        gfx->setCursor(6, 48);
        gfx->printf("TD(G%u):%d  PD(G%u):%d", cfg.radarTdPin, rTd, cfg.radarPdPin, rPd);

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_SHORT || ev == BTN_C_LONG) return;
        if (ev == BTN_A_SHORT) {
            int hiCount = 0;
            for (int i = 0; i < 30; i++) {
                if (digitalRead(cfg.radarTdPin) == HIGH) hiCount++;
                delay(10);
            }
            cfg.radarActiveLow = (hiCount >= 15);
            settingsSaveRadar();
            halBeep(1800, 25);
            break;
        }
        delay(20);
    }

    // Step 2: Move hand TOWARD radar to auto-calibrate PD Approaching direction
    gfx->fillScreen(bgMain);
    uiDrawHeader("Radar Cal 2/2");
    gfx->setTextSize(1);
    gfx->setTextColor(uiText(), bgMain);
    gfx->setCursor(6, 17);
    gfx->print("Move hand TOWARD radar");
    gfx->setTextColor(prim, bgMain);
    gfx->setCursor(6, 29);
    gfx->print("Auto-detecting PD...");
    uiDrawFooter("Move hand in  C:Skip");

    uint32_t t0 = millis();
    bool detected = false;
    while (millis() - t0 < 7000) {
        int rawTd = digitalRead(cfg.radarTdPin);
        int rawPd = digitalRead(cfg.radarPdPin);
        bool active = cfg.radarActiveLow ? (rawTd == LOW) : (rawTd == HIGH);

        gfx->fillRect(6, 46, 148, 16, bgMain);
        gfx->setTextColor(active ? COL_GREEN : COL_GRAY, bgMain);
        gfx->setCursor(6, 48);
        gfx->printf("TD:%s  PD:%d", active ? "DETECT" : "IDLE  ", rawPd);

        if (active) {
            cfg.radarInvertDir = (rawPd == HIGH);
            settingsSaveRadar();
            detected = true;
            halBeep(2100, 40);
            break;
        }
        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_SHORT || ev == BTN_C_LONG) break;
        delay(20);
    }

    uiDrawMessage("Radar Calibrated",
                  cfg.radarActiveLow ? "TD: Active-LOW" : "TD: Active-HIGH",
                  detected ? (cfg.radarInvertDir ? "PD: Inverted" : "PD: Normal") : "PD: Kept current",
                  COL_GREEN);
    delay(1200);
}

// =============================================================================
// Live 60GHz Radar Desk Dock (with optional BLE HID for Tablet/Phone actions)
// =============================================================================
static void runRadarLiveDock() {
    radarInit();
    g_sleepInhibit = true;

    bool useBle = radarActionNeedsBle(cfg.radarAction);
    BLECharacteristic* inputMouse = nullptr;
    BLECharacteristic* inputCons  = nullptr;

    if (useBle) {
        if (WiFi.status() == WL_CONNECTED || WiFi.getMode() != WIFI_OFF) {
            WiFi.disconnect(true);
            WiFi.mode(WIFI_OFF);
            delay(50);
        }
        uiDrawMessage("60GHz Radar BT", "Starting Bluetooth...", "Pair: StickStudy Radar", uiPrimary());
        s_rBleConnected = false;
        BLEDevice::init("StickStudy Radar");
        BLEServer* pServer = BLEDevice::createServer();
        pServer->setCallbacks(new RadarBleCb());

        BLEHIDDevice* hid = new BLEHIDDevice(pServer);
        inputMouse = hid->inputReport(1);
        inputCons  = hid->inputReport(2);
        hid->manufacturer()->setValue("M5Stack");
        hid->pnp(0x02, 0xe502, 0xa111, 0x0210);
        hid->hidInfo(0x00, 0x01);

        BLESecurity* pSec = new BLESecurity();
        pSec->setAuthenticationMode(ESP_LE_AUTH_BOND);

        hid->reportMap((uint8_t*)RADAR_HID_MAP, sizeof(RADAR_HID_MAP));
        hid->startServices();

        BLEAdvertising* pAdv = pServer->getAdvertising();
        pAdv->setAppearance(HID_MOUSE);
        pAdv->addServiceUUID(hid->hidService()->getUUID());
        pAdv->start();
        hid->setBatteryLevel(halGetBatteryPercent());
    }

    uint8_t sweep = 0;
    uint32_t lastDraw = 0;
    bool redrawStatic = true;

    while (true) {
        uint32_t now = millis();
        RadarState st;
        bool fired = checkRadarTrigger(st);

        if (fired) {
            executeRadarAction(cfg.radarAction, inputMouse, inputCons);
            redrawStatic = true;
        }

        if (redrawStatic) {
            redrawStatic = false;
            gfx->fillScreen(uiBg());
            uiDrawHeader(useBle ? "Radar BT Dock" : "60GHz Radar");
            uiDrawFooter("A:Test  B:Act  H-C:Ex");
        }

        if (now - lastDraw >= 90) {
            lastDraw = now;
            sweep = (sweep + 2) % 22;

            uint16_t bgMain = uiBg();
            uint16_t prim   = uiPrimary();
            uint16_t sec    = uiSecondary();

            // Left animated 60GHz radar scope
            const int cx = 28, cy = 42;
            gfx->fillRect(4, 16, 48, 52, bgMain);
            gfx->drawCircle(cx, cy, 22, sec);
            gfx->drawCircle(cx, cy, 12, COL_DARKGRAY);
            gfx->drawCircle(cx, cy, sweep, st.target ? (st.approaching ? COL_GREEN : COL_YELLOW) : prim);
            gfx->fillCircle(cx, cy, 3, st.target ? COL_RED : prim);

            // Right telemetry readout
            gfx->fillRect(56, 15, 102, 54, bgMain);
            gfx->setTextSize(1);
            gfx->setTextColor(st.target ? COL_GREEN : COL_GRAY, bgMain);
            gfx->setCursor(58, 16);
            if (st.target) {
                gfx->print(st.approaching ? "TARGET: APPROACH" : "TARGET: DEPART");
            } else {
                gfx->print("SCAN: CLEAR 60GHz");
            }

            gfx->setTextColor(uiText(), bgMain);
            gfx->setCursor(58, 28);
            String actStr = String(radarActionName(cfg.radarAction));
            if (actStr.length() > 16) actStr = actStr.substring(0, 16);
            gfx->print(actStr);

            gfx->setTextColor(COL_GRAY, bgMain);
            gfx->setCursor(58, 40);
            gfx->printf("Mode:%s", radarTrigModeName(cfg.radarTrigMode));

            gfx->setTextColor(useBle ? (s_rBleConnected ? COL_GREEN : COL_YELLOW) : prim, bgMain);
            gfx->setCursor(58, 53);
            if (useBle) {
                gfx->printf("BLE:%s #%lu", s_rBleConnected ? "OK" : "WAIT", (unsigned long)s_triggerCount);
            } else {
                gfx->printf("Trigs: %lu", (unsigned long)s_triggerCount);
            }
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_LONG) {
            break;
        } else if (ev == BTN_A_SHORT) {
            executeRadarAction(cfg.radarAction, inputMouse, inputCons);
            redrawStatic = true;
        } else if (ev == BTN_B_SHORT) {
            bool prevBle = radarActionNeedsBle(cfg.radarAction);
            cfg.radarAction = (cfg.radarAction + 1) % RACT_COUNT;
            settingsSaveRadar();
            halBeep(1400, 12);
            if (radarActionNeedsBle(cfg.radarAction) != prevBle) {
                if (useBle) BLEDevice::deinit(true);
                g_sleepInhibit = false;
                runRadarLiveDock();
                return;
            }
        }
        delay(12);
    }

    if (useBle) BLEDevice::deinit(true);
    g_sleepInhibit = false;
    halResetIdleTimer();
}

// =============================================================================
// Action Picker Submenu (All 18 Working Actions)
// =============================================================================
static void runActionPicker() {
    int sel = cfg.radarAction % RACT_COUNT;
    int top = 0;
    bool redraw = true;

    while (true) {
        const int VISIBLE = 5;
        if (sel < top) top = sel;
        if (sel >= top + VISIBLE) top = sel - VISIBLE + 1;

        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            uint16_t prim   = uiPrimary();
            gfx->fillScreen(bgMain);
            uiDrawHeader("Radar Action");

            for (int i = 0; i < VISIBLE && (top + i) < RACT_COUNT; i++) {
                int idx = top + i;
                int y = BODY_Y + 2 + i * 11;
                bool act = (idx == sel);
                uint16_t bg = act ? prim : bgMain;
                uint16_t fg = act ? uiContrastOn(bg) : uiText();
                gfx->fillRect(2, y, SCREEN_W - 4, 10, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(4, y + 1);
                if (idx == cfg.radarAction) gfx->print("*");
                gfx->print(ACTION_NAMES[idx]);
            }
            uiDrawFooter("A:Select B:Dn H-C:Back");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) { sel = (sel + 1) % RACT_COUNT; redraw = true; }
        else if (ev == BTN_C_SHORT) { sel = (sel + RACT_COUNT - 1) % RACT_COUNT; redraw = true; }
        else if (ev == BTN_C_LONG) return;
        else if (ev == BTN_A_SHORT) {
            cfg.radarAction = (uint8_t)sel;
            settingsSaveRadar();
            halBeep(1800, 25);
            uiDrawMessage("Action Saved", ACTION_NAMES[sel], "", COL_GREEN);
            delay(750);
            return;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}

// =============================================================================
// Main Menu "Radar" App Entry Point
// =============================================================================
void appRadarRun() {
    int sel = 0;
    const int COUNT = 5;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            uint16_t prim   = uiPrimary();
            gfx->fillScreen(bgMain);
            uiDrawHeader("60GHz Radar");

            char l0[30], l1[30], l2[30], l3[30];
            snprintf(l0, sizeof(l0), "Start Live Radar Dock >");
            snprintf(l1, sizeof(l1), "Action: %s", radarActionName(cfg.radarAction));
            snprintf(l2, sizeof(l2), "Trigger: %s", radarTrigModeName(cfg.radarTrigMode));
            snprintf(l3, sizeof(l3), "Bg Sensing: %s", cfg.radarEnabled ? "ON" : "OFF");
            const char* items[5] = { l0, l1, l2, l3, "Calibrate Radar >" };

            for (int i = 0; i < COUNT; i++) {
                int y = BODY_Y + 2 + i * 11;
                bool act = (i == sel);
                uint16_t bg = act ? prim : bgMain;
                uint16_t fg = act ? uiContrastOn(bg) : uiText();
                gfx->fillRect(2, y, SCREEN_W - 4, 10, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(4, y + 1);
                String s(items[i]);
                if (s.length() > 25) s = s.substring(0, 25);
                gfx->print(s);
            }
            uiDrawFooter("A:Open/Tog B:Dn H-C:Ex");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) { sel = (sel + 1) % COUNT; redraw = true; }
        else if (ev == BTN_C_SHORT) { sel = (sel + COUNT - 1) % COUNT; redraw = true; }
        else if (ev == BTN_C_LONG) return;
        else if (ev == BTN_A_SHORT) {
            halBeep(1500, 18);
            if (sel == 0) {
                runRadarLiveDock();
            } else if (sel == 1) {
                runActionPicker();
            } else if (sel == 2) {
                cfg.radarTrigMode = (cfg.radarTrigMode + 1) % 4;
                settingsSaveRadar();
            } else if (sel == 3) {
                cfg.radarEnabled = !cfg.radarEnabled;
                settingsSaveRadar();
                if (cfg.radarEnabled) radarInit();
            } else {
                radarRunCalibrate();
            }
            redraw = true;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}
