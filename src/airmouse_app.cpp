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

// Composite BLE HID Report Map:
//   Report ID 1: 3-Button + Wheel Relative Mouse
//   Report ID 2: Standard 104-Key Keyboard (for BT Gesture Shortcuts)
static const uint8_t COMBO_HID_REPORT_MAP[] = {
    // --- Report ID 1: Mouse ---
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
    0xC0,              // End Collection

    // --- Report ID 2: Keyboard (for BT Gesture Shortcuts) ---
    0x05, 0x01,        // Usage Page (Generic Desktop Ctrls)
    0x09, 0x06,        // Usage (Keyboard)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x02,        //   Report ID (2)
    0x05, 0x07,        //   Usage Page (Kbrd/Keypad)
    0x19, 0xE0,        //   Usage Minimum (Left Control)
    0x29, 0xE7,        //   Usage Maximum (Right GUI)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x01,        //   Logical Maximum (1)
    0x75, 0x01,        //   Report Size (1)
    0x95, 0x08,        //   Report Count (8)
    0x81, 0x02,        //   Input (Data,Var,Abs) - Modifier byte
    0x95, 0x01,        //   Report Count (1)
    0x75, 0x08,        //   Report Size (8)
    0x81, 0x03,        //   Input (Const,Var,Abs) - Reserved byte
    0x95, 0x06,        //   Report Count (6)
    0x75, 0x08,        //   Report Size (8)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x65,        //   Logical Maximum (101)
    0x05, 0x07,        //   Usage Page (Kbrd/Keypad)
    0x19, 0x00,        //   Usage Minimum (0)
    0x29, 0x65,        //   Usage Maximum (101)
    0x81, 0x00,        //   Input (Data,Array,Abs) - 6 Keycodes
    0xC0               // End Collection
};

#define HID_MOD_LALT     0x04
#define HID_KEY_ENTER    0x28
#define HID_KEY_ESC      0x29
#define HID_KEY_SPACE    0x2C
#define HID_KEY_RIGHT    0x4F
#define HID_KEY_LEFT     0x50
#define HID_KEY_DOWN     0x51
#define HID_KEY_UP       0x52

static void sendBleKeyTap(BLECharacteristic* kbdChar, uint8_t mod, uint8_t keycode) {
    if (!s_bleConnected || !kbdChar) return;
    uint8_t down[8] = { mod, 0, keycode, 0, 0, 0, 0, 0 };
    uint8_t up[8]   = { 0,   0, 0,       0, 0, 0, 0, 0 };
    kbdChar->setValue(down, 8);
    kbdChar->notify();
    delay(22);
    kbdChar->setValue(up, 8);
    kbdChar->notify();
}

static void sendBleMousePulse(BLECharacteristic* mouseChar, uint8_t btns, int8_t dx, int8_t dy, int8_t wheel) {
    if (!s_bleConnected || !mouseChar) return;
    uint8_t rep[4] = { btns, (uint8_t)dx, (uint8_t)dy, (uint8_t)wheel };
    mouseChar->setValue(rep, 4);
    mouseChar->notify();
}

// ==============================================================================
// Shared BLE HID Session (false = BT Air Mouse, true = BT Gesture Remote)
// ==============================================================================
static void runBleHidSession(bool startInGestureMode) {
    if (!g_imuReady && !imuInit()) {
        uiDrawMessage("IMU Error", "MPU6886 not found!", "", COL_RED);
        delay(1200);
        return;
    }

    // Keep device's own firmware immune from tilt gestures
    g_handsFreeGestures = false;
    g_sleepInhibit = true;

    if (WiFi.status() == WL_CONNECTED || WiFi.getMode() != WIFI_OFF) {
        WiFi.disconnect(true);
        WiFi.mode(WIFI_OFF);
        delay(60);
    }

    uiDrawMessage(startInGestureMode ? "BT Gesture" : "BT Air Mouse",
                  "Starting Bluetooth...", "Hold still to zero gyro", uiPrimary());
    imuZeroGyroBiasOnly();

    s_bleConnected = false;
    BLEDevice::init("StickStudy BT");
    BLEServer* pServer = BLEDevice::createServer();
    pServer->setCallbacks(new AirMouseServerCb());

    BLEHIDDevice* hid = new BLEHIDDevice(pServer);
    BLECharacteristic* inputMouse = hid->inputReport(1);
    BLECharacteristic* inputKbd   = hid->inputReport(2);

    hid->manufacturer()->setValue("M5Stack");
    hid->pnp(0x02, 0xe502, 0xa111, 0x0210);
    hid->hidInfo(0x00, 0x01);

    BLESecurity* pSec = new BLESecurity();
    pSec->setAuthenticationMode(ESP_LE_AUTH_BOND);

    hid->reportMap((uint8_t*)COMBO_HID_REPORT_MAP, sizeof(COMBO_HID_REPORT_MAP));
    hid->startServices();

    BLEAdvertising* pAdv = pServer->getAdvertising();
    pAdv->setAppearance(HID_MOUSE);
    pAdv->addServiceUUID(hid->hidService()->getUUID());
    pAdv->start();
    hid->setBatteryLevel(halGetBatteryPercent());

    uint8_t gestProfile = 0;
    const char* PROFILE_NAMES[3] = { "Slides/Keys", "Reels/Scroll", "Browser Nav" };

    bool tiltCursor = false; // In AirMouse mode: false=Gyro, true=TiltJoy
    uint8_t speedMult = cfg.airMouseSpeed;
    if (speedMult < 1 || speedMult > 4) speedMult = 2;

    bool lastConn = !s_bleConnected;
    bool redraw = true;
    uint32_t lastReportMs = 0;
    uint32_t lastUiMs = 0;

    uint8_t prevBtns = 0;
    bool aDown = false;
    uint32_t aDownMs = 0;
    bool bDown = false;
    uint32_t bDownMs = 0;
    bool bScrollUsed = false;
    bool cDown = false;
    uint32_t cDownMs = 0;

    bool gestLatched = false;
    uint32_t lastGestFireMs = 0;
    const char* lastActionStr = "Ready";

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
            uiDrawHeader(startInGestureMode ? "BT Gesture" : "BT Air Mouse");

            gfx->setTextSize(1);
            gfx->setTextColor(s_bleConnected ? COL_GREEN : COL_YELLOW, bgMain);
            gfx->setCursor(6, 15);
            gfx->print(s_bleConnected ? "BLE: Connected!" : "Pair: StickStudy BT");

            if (!startInGestureMode) {
                gfx->setTextColor(uiText(), bgMain);
                gfx->setCursor(6, 27);
                gfx->printf("Mode:%s  Spd:%ux", tiltCursor ? "TiltJoy" : "GyroAir", speedMult);
                gfx->setTextColor(COL_GRAY, bgMain);
                gfx->setCursor(6, 39);
                gfx->print("A:LClick/Drag B:RClick");
                gfx->setCursor(6, 50);
                gfx->print("Hold B+Tilt:Scroll");
                uiDrawFooter("C:Mode/Spd  H-C:Exit");
            } else {
                gfx->setTextColor(prim, bgMain);
                gfx->setCursor(6, 27);
                gfx->printf("Prof: %s", PROFILE_NAMES[gestProfile]);
                gfx->setTextColor(COL_GRAY, bgMain);
                gfx->setCursor(6, 39);
                if (gestProfile == 0)      gfx->print("L/R:Arr F:Ent B:Esc");
                else if (gestProfile == 1) gfx->print("F/B:Scroll L:Back R:Play");
                else                       gfx->print("L/R:Back/Fwd F/B:Scroll");
                gfx->setTextColor(uiText(), bgMain);
                gfx->setCursor(6, 51);
                gfx->printf("Sent: %s", lastActionStr);
                uiDrawFooter("A:Click B:Prof H-C:Exit");
            }
        }

        bool aRaw = (digitalRead(PIN_BTN_A) == LOW);
        bool bRaw = (digitalRead(PIN_BTN_B) == LOW);
        bool cRaw = (digitalRead(PIN_BTN_C) == LOW);

        if (cRaw && !cDown) {
            cDown = true;
            cDownMs = now;
        } else if (cRaw && cDown && (now - cDownMs) >= 650) {
            break;
        } else if (!cRaw && cDown) {
            cDown = false;
            if (!startInGestureMode) {
                if (speedMult < 4) speedMult++;
                else { speedMult = 1; tiltCursor = !tiltCursor; }
            } else {
                gestProfile = (gestProfile + 1) % 3;
            }
            halBeep(1500, 15);
            redraw = true;
        }

        if (!startInGestureMode) {
            // ------------------------------------------------------------------
            // MODE 1: Bluetooth Air Mouse
            // ------------------------------------------------------------------
            uint8_t mouseBtns = aRaw ? 0x01 : 0x00;

            if (bRaw && !bDown) {
                bDown = true;
                bDownMs = now;
                bScrollUsed = false;
            } else if (!bRaw && bDown) {
                bDown = false;
                if (!bScrollUsed && (now - bDownMs) < 450 && s_bleConnected) {
                    sendBleMousePulse(inputMouse, (uint8_t)(mouseBtns | 0x02), 0, 0, 0);
                    delay(18);
                }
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
                    } else if (!tiltCursor) {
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
                        sendBleMousePulse(inputMouse, mouseBtns, dx, dy, wheel);
                    }

                    if (now - lastUiMs > 120) {
                        lastUiMs = now;
                        uint16_t bgMain = uiBg();
                        gfx->fillRect(118, 27, 38, 10, bgMain);
                        gfx->setTextSize(1);
                        gfx->setTextColor(uiPrimary(), bgMain);
                        gfx->setCursor(118, 27);
                        gfx->printf("%+d,%+d", dx, dy);
                    }
                }
            }
        } else {
            // ------------------------------------------------------------------
            // MODE 2: Bluetooth Gesture Remote (Sends BT HID Keys & Scrolls!)
            // ------------------------------------------------------------------
            if (aRaw && !aDown) {
                aDown = true;
                aDownMs = now;
            } else if (!aRaw && aDown) {
                aDown = false;
                if ((now - aDownMs) < 500 && s_bleConnected) {
                    sendBleMousePulse(inputMouse, 0x01, 0, 0, 0);
                    delay(18);
                    sendBleMousePulse(inputMouse, 0x00, 0, 0, 0);
                    lastActionStr = "Left Click";
                    halBeep(1800, 12);
                    redraw = true;
                }
            }

            if (bRaw && !bDown) {
                bDown = true;
                bDownMs = now;
            } else if (!bRaw && bDown) {
                bDown = false;
                if ((now - bDownMs) < 500) {
                    gestProfile = (gestProfile + 1) % 3;
                    halBeep(1500, 15);
                    redraw = true;
                }
            }

            if (now - lastReportMs >= 25) {
                lastReportMs = now;
                ImuSample s;
                if (imuRead(s)) {
                    float thresh = sinf((float)cfg.imuTiltThresh * 0.0174533f);
                    if (thresh < 0.22f) thresh = 0.22f;
                    float relThresh = thresh * 0.55f;

                    float absF = fabsf(s.fwd);
                    float absL = fabsf(s.left);

                    if (absF < relThresh && absL < relThresh) {
                        gestLatched = false;
                    } else if (!gestLatched && (now - lastGestFireMs) >= 340 && s_bleConnected) {
                        gestLatched = true;
                        lastGestFireMs = now;
                        halBeep(1650, 14);

                        if (absL >= absF) {
                            if (s.left > 0.0f) {
                                // Calibrated LEFT tilt
                                if (gestProfile == 0) {
                                    sendBleKeyTap(inputKbd, 0, HID_KEY_LEFT);
                                    lastActionStr = "Left Arrow";
                                } else {
                                    sendBleKeyTap(inputKbd, HID_MOD_LALT, HID_KEY_LEFT);
                                    lastActionStr = "Alt+Left (Back)";
                                }
                            } else {
                                // Calibrated RIGHT tilt
                                if (gestProfile == 0) {
                                    sendBleKeyTap(inputKbd, 0, HID_KEY_RIGHT);
                                    lastActionStr = "Right Arrow";
                                } else if (gestProfile == 1) {
                                    sendBleKeyTap(inputKbd, 0, HID_KEY_SPACE);
                                    lastActionStr = "Space (Play/Pause)";
                                } else {
                                    sendBleKeyTap(inputKbd, HID_MOD_LALT, HID_KEY_RIGHT);
                                    lastActionStr = "Alt+Right (Fwd)";
                                }
                            }
                        } else {
                            if (s.fwd > 0.0f) {
                                // Calibrated FORWARD tilt
                                if (gestProfile == 0) {
                                    sendBleKeyTap(inputKbd, 0, HID_KEY_ENTER);
                                    lastActionStr = "Enter / Next";
                                } else {
                                    sendBleMousePulse(inputMouse, 0, 0, 0, -5);
                                    lastActionStr = "Scroll Down";
                                }
                            } else {
                                // Calibrated BACKWARD tilt
                                if (gestProfile == 0) {
                                    sendBleKeyTap(inputKbd, 0, HID_KEY_ESC);
                                    lastActionStr = "Escape / Back";
                                } else {
                                    sendBleMousePulse(inputMouse, 0, 0, 0, 5);
                                    lastActionStr = "Scroll Up";
                                }
                            }
                        }
                        redraw = true;
                    }
                }
            }
        }

        delay(4);
    }

    BLEDevice::deinit(true);
    g_handsFreeGestures = false;
    g_sleepInhibit = false;
    halResetIdleTimer();
}

// ==============================================================================
// Main Air Mouse & BT Gesture Menu
// ==============================================================================
void appAirMouseRun() {
    g_handsFreeGestures = false;
    int sel = 0;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            uint16_t cBg    = uiCardBg();
            uint16_t prim   = uiPrimary();

            gfx->fillScreen(bgMain);
            uiDrawHeader("BT Air Mouse");

            const char* titles[3] = {
                "1. BT Air Mouse",
                "2. BT Gesture Remote",
                "3. Calibrate IMU >"
            };
            const char* subs[3] = {
                "Smooth PC/Phone Cursor",
                "Tilt -> BT Keys & Scroll",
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
            if (sel == 0)      runBleHidSession(false);
            else if (sel == 1) runBleHidSession(true);
            else               imuRunCalibrateWizard();
            redraw = true;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}
