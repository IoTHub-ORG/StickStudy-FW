#include "airmouse_app.h"
#include "imu.h"
#include "hal.h"
#include "ui.h"
#include <WiFi.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <BLEHIDDevice.h>
#include <HIDTypes.h>

static bool s_bleConnected = false;

class AirMouseServerCb : public BLEServerCallbacks {
    void onConnect(BLEServer* pServer) override {
        (void)pServer;
        s_bleConnected = true;
    }
    void onDisconnect(BLEServer* pServer) override {
        s_bleConnected = false;
        pServer->getAdvertising()->start();
    }
};

// Standard 3-Button + Wheel Relative HID Mouse Report Map (Report ID 1)
static const uint8_t MOUSE_REPORT_MAP[] = {
    0x05, 0x01,        // Usage Page (Generic Desktop Ctrls)
    0x09, 0x02,        // Usage (Mouse)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x01,        //   Report ID (1)
    0x09, 0x01,        //   Usage (Pointer)
    0xA1, 0x00,        //   Collection (Physical)
    0x05, 0x09,        //     Usage Page (Button)
    0x19, 0x01,        //     Usage Minimum (0x01)
    0x29, 0x03,        //     Usage Maximum (0x03)
    0x15, 0x00,        //     Logical Minimum (0)
    0x25, 0x01,        //     Logical Maximum (1)
    0x95, 0x03,        //     Report Count (3)
    0x75, 0x01,        //     Report Size (1)
    0x81, 0x02,        //     Input (Data,Var,Abs)
    0x95, 0x01,        //     Report Count (1)
    0x75, 0x05,        //     Report Size (5)
    0x81, 0x03,        //     Input (Const,Var,Abs)
    0x05, 0x01,        //     Usage Page (Generic Desktop Ctrls)
    0x09, 0x30,        //     Usage (X)
    0x09, 0x31,        //     Usage (Y)
    0x09, 0x38,        //     Usage (Wheel)
    0x15, 0x81,        //     Logical Minimum (-127)
    0x25, 0x7F,        //     Logical Maximum (127)
    0x75, 0x08,        //     Report Size (8)
    0x95, 0x03,        //     Report Count (3)
    0x81, 0x06,        //     Input (Data,Var,Rel)
    0xC0,              //   End Collection
    0xC0               // End Collection
};

// ==============================================================================
// Option 1: Bluetooth LE Air Mouse Mode
// ==============================================================================
static void runBluetoothAirMouse() {
    if (!g_imuReady && !imuInit()) {
        uiDrawMessage("IMU Error", "MPU6886 not found!", "", COL_RED);
        delay(1200);
        return;
    }

    bool prevGestures = g_handsFreeGestures;
    g_handsFreeGestures = false;
    g_sleepInhibit = true;

    if (WiFi.status() == WL_CONNECTED || WiFi.getMode() != WIFI_OFF) {
        WiFi.disconnect(true);
        WiFi.mode(WIFI_OFF);
        delay(60);
    }

    uiDrawMessage("BT Air Mouse", "Starting Bluetooth...", "Hold still to zero gyro", uiPrimary());
    imuZeroGyroBiasOnly();

    s_bleConnected = false;
    BLEDevice::init("StickStudy AirMouse");
    BLEServer* pServer = BLEDevice::createServer();
    pServer->setCallbacks(new AirMouseServerCb());

    BLEHIDDevice* hid = new BLEHIDDevice(pServer);
    BLECharacteristic* inputMouse = hid->inputReport(1);
    hid->manufacturer()->setValue("M5Stack");
    hid->pnp(0x02, 0xe502, 0xa111, 0x0210);
    hid->hidInfo(0x00, 0x01);

    BLESecurity* pSec = new BLESecurity();
    pSec->setAuthenticationMode(ESP_LE_AUTH_BOND);

    hid->reportMap((uint8_t*)MOUSE_REPORT_MAP, sizeof(MOUSE_REPORT_MAP));
    hid->startServices();

    BLEAdvertising* pAdv = pServer->getAdvertising();
    pAdv->setAppearance(HID_MOUSE);
    pAdv->addServiceUUID(hid->hidService()->getUUID());
    pAdv->start();
    hid->setBatteryLevel(halGetBatteryPercent());

    bool tiltMode = false; // false = Gyro Air Mouse, true = Tilt Joystick Mouse
    uint8_t speedMult = cfg.airMouseSpeed;
    if (speedMult < 1 || speedMult > 4) speedMult = 2;

    bool lastConn = !s_bleConnected;
    bool redraw = true;
    uint32_t lastReportMs = 0;
    uint32_t lastUiMs = 0;

    uint8_t prevBtns = 0;
    bool bDown = false;
    uint32_t bDownMs = 0;
    bool bScrollUsed = false;

    uint32_t cDownMs = 0;
    bool cDown = false;

    while (true) {
        uint32_t now = millis();
        if (s_bleConnected != lastConn) {
            lastConn = s_bleConnected;
            redraw = true;
            halBeep(s_bleConnected ? 2000 : 800, 30);
        }

        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            uint16_t prim   = uiPrimary();
            gfx->fillScreen(bgMain);
            uiDrawHeader("BT Air Mouse");

            gfx->setTextSize(1);
            gfx->setTextColor(s_bleConnected ? COL_GREEN : COL_YELLOW, bgMain);
            gfx->setCursor(6, 16);
            gfx->print(s_bleConnected ? "BLE: Connected!" : "Pair: StickStudy AirMouse");

            gfx->setTextColor(uiText(), bgMain);
            gfx->setCursor(6, 28);
            gfx->printf("Mode:%s  Spd:%ux", tiltMode ? "TiltJoy" : "GyroAir", speedMult);

            gfx->setTextColor(COL_GRAY, bgMain);
            gfx->setCursor(6, 40);
            gfx->print("A:LClick/Drag B:RClick");
            gfx->setCursor(6, 51);
            gfx->print("Hold B+Tilt:Scroll");

            uiDrawFooter("C:Mode/Spd  H-C:Exit");
        }

        bool aPressed = (digitalRead(PIN_BTN_A) == LOW);
        bool bRaw     = (digitalRead(PIN_BTN_B) == LOW);
        bool cRaw     = (digitalRead(PIN_BTN_C) == LOW);

        uint8_t mouseBtns = 0;
        if (aPressed) mouseBtns |= 0x01; // Left button (click & drag)

        if (bRaw && !bDown) {
            bDown = true;
            bDownMs = now;
            bScrollUsed = false;
        } else if (!bRaw && bDown) {
            bDown = false;
            if (!bScrollUsed && (now - bDownMs) < 450 && s_bleConnected) {
                uint8_t rClick[4] = { (uint8_t)(mouseBtns | 0x02), 0, 0, 0 };
                inputMouse->setValue(rClick, 4);
                inputMouse->notify();
                delay(18);
            }
        }

        if (cRaw && !cDown) {
            cDown = true;
            cDownMs = now;
        } else if (cRaw && cDown && (now - cDownMs) >= 650) {
            break;
        } else if (!cRaw && cDown) {
            cDown = false;
            if (speedMult < 4) {
                speedMult++;
            } else {
                speedMult = 1;
                tiltMode = !tiltMode;
            }
            halBeep(1500, 15);
            redraw = true;
        }

        if (now - lastReportMs >= 16) {
            lastReportMs = now;
            ImuSample s;
            if (imuRead(s) && s_bleConnected) {
                int8_t dx = 0, dy = 0, wheel = 0;
                float gain = 0.22f * (float)speedMult;

                if (bDown && (now - bDownMs) >= 220) {
                    if (fabsf(s.fwd) > 0.14f) {
                        wheel = (int8_t)constrain((int)(-s.fwd * 6.0f), -12, 12);
                        bScrollUsed = true;
                    }
                } else if (!tiltMode) {
                    float yRate = (fabsf(s.yawRate)   < 3.5f) ? 0.0f : s.yawRate;
                    float pRate = (fabsf(s.pitchRate) < 3.5f) ? 0.0f : s.pitchRate;
                    dx = (int8_t)constrain((int)(-yRate * gain), -127, 127);
                    dy = (int8_t)constrain((int)( pRate * gain), -127, 127);
                } else {
                    float lx = (fabsf(s.left) < 0.10f) ? 0.0f : s.left;
                    float fy = (fabsf(s.fwd)  < 0.10f) ? 0.0f : s.fwd;
                    dx = (int8_t)constrain((int)(-lx * 14.0f * speedMult), -127, 127);
                    dy = (int8_t)constrain((int)( fy * 14.0f * speedMult), -127, 127);
                }

                if (dx != 0 || dy != 0 || wheel != 0 || mouseBtns != prevBtns) {
                    prevBtns = mouseBtns;
                    uint8_t report[4] = { mouseBtns, (uint8_t)dx, (uint8_t)dy, (uint8_t)wheel };
                    inputMouse->setValue(report, 4);
                    inputMouse->notify();
                }

                if (now - lastUiMs > 120) {
                    lastUiMs = now;
                    uint16_t bgMain = uiBg();
                    gfx->fillRect(118, 28, 38, 10, bgMain);
                    gfx->setTextSize(1);
                    gfx->setTextColor(uiPrimary(), bgMain);
                    gfx->setCursor(118, 28);
                    gfx->printf("%+d,%+d", dx, dy);
                }
            }
        }

        delay(4);
    }

    BLEDevice::deinit(true);
    g_handsFreeGestures = prevGestures;
    g_sleepInhibit = false;
    halResetIdleTimer();
}

// ==============================================================================
// Option 2: Hands-Free Kinetic Gesture Controller
// ==============================================================================
static void runHandsFreeController() {
    if (!g_imuReady && !imuInit()) {
        uiDrawMessage("IMU Error", "MPU6886 not found!", "", COL_RED);
        delay(1200);
        return;
    }

    bool redraw = true;
    uint32_t lastLive = 0;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            uint16_t prim   = uiPrimary();
            gfx->fillScreen(bgMain);
            uiDrawHeader("Hands-Free Ctrl");

            gfx->setTextSize(1);
            gfx->setTextColor(g_handsFreeGestures ? COL_GREEN : COL_YELLOW, bgMain);
            gfx->setCursor(6, 16);
            gfx->printf("Gestures: %s", g_handsFreeGestures ? "ACTIVE (Global)" : "OFF");

            gfx->setTextColor(uiText(), bgMain);
            gfx->setCursor(6, 28);
            gfx->print("L/R:Prev/Next  Fwd:OK");
            gfx->setCursor(6, 39);
            gfx->print("Hold Back:Exit/Back");

            uiDrawFooter("A:Toggle  B:Cal  H-C:Ex");
        }

        if (millis() - lastLive > 100) {
            lastLive = millis();
            ImuSample s;
            if (imuRead(s)) {
                uint16_t bgMain = uiBg();
                uint16_t prim   = uiPrimary();
                gfx->fillRect(6, 53, 148, 13, bgMain);
                gfx->setTextSize(1);
                gfx->setTextColor(prim, bgMain);
                gfx->setCursor(6, 55);

                const char* dir = "CENTER";
                if (fabsf(s.fwd) >= fabsf(s.left)) {
                    if (s.fwd > 0.25f) dir = "FORWARD (A)";
                    else if (s.fwd < -0.25f) dir = "BACKWARD (Exit)";
                } else {
                    if (s.left > 0.25f) dir = "LEFT (Prev)";
                    else if (s.left < -0.25f) dir = "RIGHT (Next)";
                }
                gfx->printf("Dir: %s", dir);
            }
        }

        bool aDown = (digitalRead(PIN_BTN_A) == LOW);
        bool bDown = (digitalRead(PIN_BTN_B) == LOW);
        bool cDown = (digitalRead(PIN_BTN_C) == LOW);

        if (aDown) {
            delay(35);
            while (digitalRead(PIN_BTN_A) == LOW) delay(10);
            g_handsFreeGestures = !g_handsFreeGestures;
            cfg.handsFreeBoot = g_handsFreeGestures;
            settingsSaveImu();
            halBeep(g_handsFreeGestures ? 2000 : 1000, 25);
            redraw = true;
        } else if (bDown) {
            delay(35);
            while (digitalRead(PIN_BTN_B) == LOW) delay(10);
            imuRunCalibrateWizard();
            redraw = true;
        } else if (cDown) {
            uint32_t t0 = millis();
            while (digitalRead(PIN_BTN_C) == LOW && (millis() - t0) < 600) delay(10);
            if ((millis() - t0) >= 550) return;
        }
        delay(12);
    }
}

// ==============================================================================
// Main Air Mouse & Hands-Free Menu
// ==============================================================================
void appAirMouseRun() {
    int sel = 0;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            uint16_t cBg    = uiCardBg();
            uint16_t prim   = uiPrimary();

            gfx->fillScreen(bgMain);
            uiDrawHeader("Air Mouse & Ctrl");

            const char* titles[3] = {
                "1. BT Air Mouse",
                "2. Hands-Free Ctrl",
                "3. Calibrate IMU >"
            };
            const char* subs[3] = {
                "Bluetooth PC/Tab Cursor",
                g_handsFreeGestures ? "Status: ON (Tilt Nav)" : "Status: OFF (Tap to ON)",
                "Center, Fwd, Left, Up"
            };

            for (int i = 0; i < 3; i++) {
                int y = BODY_Y + 2 + i * 19;
                bool act = (i == sel);
                uint16_t bg = act ? prim : cBg;
                uint16_t fg = act ? uiContrastOn(bg) : uiText();
                gfx->fillRoundRect(4, y, SCREEN_W - 8, 17, 3, bg);
                gfx->setTextSize(1);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(8, y + 2);
                gfx->print(titles[i]);
                gfx->setTextColor(act ? fg : COL_GRAY, bg);
                gfx->setCursor(14, y + 10);
                gfx->print(subs[i]);
            }

            uiDrawFooter("A:Open  B:Dn  H-C:Exit");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) {
            sel = (sel + 1) % 3;
            redraw = true;
        } else if (ev == BTN_C_SHORT) {
            sel = (sel + 2) % 3;
            redraw = true;
        } else if (ev == BTN_C_LONG) {
            return;
        } else if (ev == BTN_A_SHORT) {
            halBeep(1500, 20);
            if (sel == 0)      runBluetoothAirMouse();
            else if (sel == 1) runHandsFreeController();
            else               imuRunCalibrateWizard();
            redraw = true;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}
