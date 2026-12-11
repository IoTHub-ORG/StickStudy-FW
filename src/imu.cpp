#include "imu.h"
#include "hal.h"
#include "ui.h"
#include <Wire.h>
#include <math.h>

#define MPU6886_ADDR         0x68
#define MPU_REG_WHO_AM_I     0x75
#define MPU_REG_PWR_MGMT_1   0x6B
#define MPU_REG_SMPLRT_DIV   0x19
#define MPU_REG_CONFIG       0x1A
#define MPU_REG_GYRO_CONFIG  0x1B
#define MPU_REG_ACCEL_CONFIG 0x1C
#define MPU_REG_ACCEL_XOUT_H 0x3B

bool g_imuReady = false;
bool g_handsFreeGestures = false;

static bool s_wireStarted = false;

// ==============================================================================
// 3D Vector Helpers
// ==============================================================================
static float vecDot(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void vecCross(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

static float vecNorm(float v[3]) {
    float len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len > 1e-5f) {
        v[0] /= len;
        v[1] /= len;
        v[2] /= len;
    }
    return len;
}

static void enforceOrthonormalBasis() {
    if (vecNorm(cfg.imuFwdAxis) < 0.1f) {
        cfg.imuFwdAxis[0] = 1.0f; cfg.imuFwdAxis[1] = 0.0f; cfg.imuFwdAxis[2] = 0.0f;
    }
    float d = vecDot(cfg.imuLeftAxis, cfg.imuFwdAxis);
    for (int i = 0; i < 3; i++) cfg.imuLeftAxis[i] -= d * cfg.imuFwdAxis[i];
    if (vecNorm(cfg.imuLeftAxis) < 0.1f) {
        float fallback[3] = { 0.0f, 1.0f, 0.0f };
        if (fabsf(cfg.imuFwdAxis[1]) > 0.8f) { fallback[0] = 0.0f; fallback[1] = 0.0f; fallback[2] = 1.0f; }
        vecCross(fallback, cfg.imuFwdAxis, cfg.imuLeftAxis);
        vecNorm(cfg.imuLeftAxis);
    }
    if (vecNorm(cfg.imuUpAxis) < 0.1f) {
        vecCross(cfg.imuFwdAxis, cfg.imuLeftAxis, cfg.imuUpAxis);
        vecNorm(cfg.imuUpAxis);
    }
}

// ==============================================================================
// Low-Level MPU6886 I2C Read/Write
// ==============================================================================
static bool mpuWriteReg(uint8_t reg, uint8_t val) {
    Wire.beginTransmission(MPU6886_ADDR);
    Wire.write(reg);
    Wire.write(val);
    return (Wire.endTransmission() == 0);
}

static bool mpuReadRaw(int16_t acc[3], int16_t gyro[3]) {
    Wire.beginTransmission(MPU6886_ADDR);
    Wire.write(MPU_REG_ACCEL_XOUT_H);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((uint8_t)MPU6886_ADDR, (uint8_t)14) != 14) return false;

    acc[0]  = (int16_t)((Wire.read() << 8) | Wire.read());
    acc[1]  = (int16_t)((Wire.read() << 8) | Wire.read());
    acc[2]  = (int16_t)((Wire.read() << 8) | Wire.read());
    Wire.read(); Wire.read(); // Skip temperature
    gyro[0] = (int16_t)((Wire.read() << 8) | Wire.read());
    gyro[1] = (int16_t)((Wire.read() << 8) | Wire.read());
    gyro[2] = (int16_t)((Wire.read() << 8) | Wire.read());
    return true;
}

bool imuInit() {
    if (!s_wireStarted) {
        Wire.begin(PIN_RTC_SDA, PIN_RTC_SCL, 100000);
        s_wireStarted = true;
    }

    Wire.beginTransmission(MPU6886_ADDR);
    Wire.write(MPU_REG_WHO_AM_I);
    if (Wire.endTransmission(false) != 0) {
        g_imuReady = false;
        return false;
    }
    if (Wire.requestFrom((uint8_t)MPU6886_ADDR, (uint8_t)1) != 1) {
        g_imuReady = false;
        return false;
    }
    uint8_t who = Wire.read();
    if (who == 0x00 || who == 0xFF) {
        g_imuReady = false;
        return false;
    }

    // Reset & configure MPU6886: +-500 dps gyro, +-4g accel, 44Hz DLPF
    mpuWriteReg(MPU_REG_PWR_MGMT_1, 0x80);
    delay(40);
    mpuWriteReg(MPU_REG_PWR_MGMT_1, 0x01);
    delay(10);
    mpuWriteReg(MPU_REG_SMPLRT_DIV, 0x04); // 200 Hz
    mpuWriteReg(MPU_REG_CONFIG, 0x03);     // 44 Hz DLPF
    mpuWriteReg(MPU_REG_GYRO_CONFIG, 0x08);// +-500 dps (65.5 LSB/deg/s)
    mpuWriteReg(MPU_REG_ACCEL_CONFIG, 0x08);// +-4g (8192 LSB/g)

    enforceOrthonormalBasis();
    g_imuReady = true;
    g_handsFreeGestures = false; // Gestures are Bluetooth-only, never local OS

    return true;
}

bool imuRead(ImuSample& out) {
    if (!g_imuReady && !imuInit()) return false;

    int16_t ra[3], rg[3];
    if (!mpuReadRaw(ra, rg)) return false;

    out.ax = (float)ra[0] / 8192.0f;
    out.ay = (float)ra[1] / 8192.0f;
    out.az = (float)ra[2] / 8192.0f;

    out.gx = ((float)rg[0] / 65.5f) - cfg.imuGyroBias[0];
    out.gy = ((float)rg[1] / 65.5f) - cfg.imuGyroBias[1];
    out.gz = ((float)rg[2] / 65.5f) - cfg.imuGyroBias[2];

    float dAcc[3] = {
        out.ax - cfg.imuCenterAcc[0],
        out.ay - cfg.imuCenterAcc[1],
        out.az - cfg.imuCenterAcc[2]
    };

    out.fwd  = vecDot(dAcc, cfg.imuFwdAxis);
    out.left = vecDot(dAcc, cfg.imuLeftAxis);
    out.up   = vecDot(dAcc, cfg.imuUpAxis);

    float cGrav[3] = { cfg.imuCenterAcc[0], cfg.imuCenterAcc[1], cfg.imuCenterAcc[2] };
    if (vecNorm(cGrav) < 0.2f) { cGrav[0] = 0.0f; cGrav[1] = 0.0f; cGrav[2] = 1.0f; }

    float pitchAxis[3], yawAxis[3];
    vecCross(cGrav, cfg.imuFwdAxis, pitchAxis);
    if (vecNorm(pitchAxis) < 0.1f) {
        pitchAxis[0] = cfg.imuLeftAxis[0]; pitchAxis[1] = cfg.imuLeftAxis[1]; pitchAxis[2] = cfg.imuLeftAxis[2];
    }

    vecCross(cGrav, cfg.imuLeftAxis, yawAxis);
    if (vecNorm(yawAxis) < 0.1f) {
        yawAxis[0] = -cfg.imuFwdAxis[0]; yawAxis[1] = -cfg.imuFwdAxis[1]; yawAxis[2] = -cfg.imuFwdAxis[2];
    }

    float omega[3] = { out.gx, out.gy, out.gz };
    out.pitchRate = vecDot(omega, pitchAxis);
    out.yawRate   = vecDot(omega, yawAxis);
    return true;
}

void imuZeroGyroBiasOnly() {
    if (!g_imuReady && !imuInit()) return;
    double sx = 0, sy = 0, sz = 0;
    int good = 0;
    for (int i = 0; i < 50; i++) {
        int16_t ra[3], rg[3];
        if (mpuReadRaw(ra, rg)) {
            sx += (double)rg[0] / 65.5;
            sy += (double)rg[1] / 65.5;
            sz += (double)rg[2] / 65.5;
            good++;
        }
        delay(5);
    }
    if (good > 10) {
        cfg.imuGyroBias[0] = (float)(sx / good);
        cfg.imuGyroBias[1] = (float)(sy / good);
        cfg.imuGyroBias[2] = (float)(sz / good);
        settingsSaveImu();
    }
}

// ==============================================================================
// Interactive Direction & Center Calibration
// ==============================================================================
static bool sampleAverage(float outAcc[3], float outGyro[3], int samples = 60) {
    double ax = 0, ay = 0, az = 0, gx = 0, gy = 0, gz = 0;
    int ok = 0;
    for (int i = 0; i < samples; i++) {
        int16_t ra[3], rg[3];
        if (mpuReadRaw(ra, rg)) {
            ax += (double)ra[0] / 8192.0;
            ay += (double)ra[1] / 8192.0;
            az += (double)ra[2] / 8192.0;
            gx += (double)rg[0] / 65.5;
            gy += (double)rg[1] / 65.5;
            gz += (double)rg[2] / 65.5;
            ok++;
        }
        delay(5);
    }
    if (ok < 15) return false;
    outAcc[0] = (float)(ax / ok);
    outAcc[1] = (float)(ay / ok);
    outAcc[2] = (float)(az / ok);
    outGyro[0] = (float)(gx / ok);
    outGyro[1] = (float)(gy / ok);
    outGyro[2] = (float)(gz / ok);
    return true;
}

bool imuRunCalibrateStep(ImuCalTarget target) {
    if (!g_imuReady && !imuInit()) {
        uiDrawMessage("IMU Error", "MPU6886 not found!", "Check I2C bus", COL_RED);
        delay(1400);
        return false;
    }

    // Pause background gestures during calibration so tilting does not auto-click
    bool prevGest = g_handsFreeGestures;
    g_handsFreeGestures = false;

    const char* title = "Calibrate IMU";
    const char* line1 = "";
    const char* line2 = "";

    switch (target) {
        case CAL_CENTER:
            title = "1. Center Pose";
            line1 = "Hold StickC STILL in";
            line2 = "your neutral hand pose";
            break;
        case CAL_FORWARD:
            title = "2. Forward Dir";
            line1 = "Tilt StickC FORWARD";
            line2 = "(Back = auto opposite)";
            break;
        case CAL_BACKWARD:
            title = "Calibrate Back";
            line1 = "Tilt StickC BACKWARD";
            line2 = "(Fwd = auto opposite)";
            break;
        case CAL_LEFT:
            title = "3. Left Dir";
            line1 = "Tilt StickC LEFT";
            line2 = "(Right = auto opposite)";
            break;
        case CAL_UP:
            title = "4. Up (Z-Axis)";
            line1 = "Tilt/Lift StickC UP";
            line2 = "(Down = auto opposite)";
            break;
    }

    bool redraw = true;
    uint32_t lastLive = 0;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            uint16_t prim   = uiPrimary();
            gfx->fillScreen(bgMain);
            uiDrawHeader(title);
            gfx->setTextSize(1);
            gfx->setTextColor(uiText(), bgMain);
            gfx->setCursor(6, 17);
            gfx->print(line1);
            gfx->setTextColor(prim, bgMain);
            gfx->setCursor(6, 29);
            gfx->print(line2);
            uiDrawFooter("A:Capture OK  C:Cancel");
        }

        if (millis() - lastLive > 120) {
            lastLive = millis();
            ImuSample s;
            if (imuRead(s)) {
                uint16_t bgMain = uiBg();
                gfx->fillRect(6, 44, 148, 22, bgMain);
                gfx->setTextSize(1);
                gfx->setTextColor(COL_GRAY, bgMain);
                gfx->setCursor(6, 45);
                gfx->printf("Acc:%+.2f %+.2f %+.2f", s.ax, s.ay, s.az);
                gfx->setCursor(6, 56);
                gfx->printf("F:%+.2f L:%+.2f U:%+.2f", s.fwd, s.left, s.up);
            }
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_SHORT || ev == BTN_C_LONG) {
            g_handsFreeGestures = prevGest;
            return false;
        } else if (ev == BTN_A_SHORT) {
            uiDrawMessage(title, "Sampling 300ms...", "Keep steady!", uiPrimary());
            float avgAcc[3], avgGyro[3];
            if (!sampleAverage(avgAcc, avgGyro, 60)) {
                uiDrawMessage("IMU Error", "Read failed!", "", COL_RED);
                delay(1000);
                g_handsFreeGestures = prevGest;
                return false;
            }

            if (target == CAL_CENTER) {
                for (int i = 0; i < 3; i++) {
                    cfg.imuCenterAcc[i] = avgAcc[i];
                    cfg.imuGyroBias[i]  = avgGyro[i];
                }
            } else if (target == CAL_FORWARD || target == CAL_BACKWARD) {
                float diff[3];
                float sign = (target == CAL_FORWARD) ? 1.0f : -1.0f;
                for (int i = 0; i < 3; i++) diff[i] = sign * (avgAcc[i] - cfg.imuCenterAcc[i]);
                if (vecNorm(diff) < 0.16f) {
                    halBeep(400, 100);
                    uiDrawMessage("Too Small!", "Tilt further (~25 deg)", "and press A again", COL_YELLOW);
                    delay(1400);
                    redraw = true;
                    continue;
                }
                for (int i = 0; i < 3; i++) cfg.imuFwdAxis[i] = diff[i];
                enforceOrthonormalBasis();
            } else if (target == CAL_LEFT) {
                float diff[3];
                for (int i = 0; i < 3; i++) diff[i] = avgAcc[i] - cfg.imuCenterAcc[i];
                float d = vecDot(diff, cfg.imuFwdAxis);
                for (int i = 0; i < 3; i++) diff[i] -= d * cfg.imuFwdAxis[i];
                if (vecNorm(diff) < 0.16f) {
                    halBeep(400, 100);
                    uiDrawMessage("Too Small!", "Tilt LEFT further", "and press A again", COL_YELLOW);
                    delay(1400);
                    redraw = true;
                    continue;
                }
                for (int i = 0; i < 3; i++) cfg.imuLeftAxis[i] = diff[i];
                enforceOrthonormalBasis();
            } else if (target == CAL_UP) {
                float diff[3];
                for (int i = 0; i < 3; i++) diff[i] = avgAcc[i] - cfg.imuCenterAcc[i];
                if (vecNorm(diff) >= 0.16f) {
                    for (int i = 0; i < 3; i++) cfg.imuUpAxis[i] = diff[i];
                } else {
                    vecCross(cfg.imuFwdAxis, cfg.imuLeftAxis, cfg.imuUpAxis);
                    vecNorm(cfg.imuUpAxis);
                }
            }

            settingsSaveImu();
            halBeep(2000, 35);
            uiDrawMessage(title, "Saved!", "Opposite auto-mapped", COL_GREEN);
            delay(750);
            g_handsFreeGestures = prevGest;
            return true;
        }
        delay(12);
    }
}

void imuRunCalibrateWizard() {
    if (!imuRunCalibrateStep(CAL_CENTER))  return;
    if (!imuRunCalibrateStep(CAL_FORWARD)) return;
    if (!imuRunCalibrateStep(CAL_LEFT))    return;
    if (!imuRunCalibrateStep(CAL_UP))      return;
    halBeep(2200, 50);
    uiDrawMessage("All Calibrated!", "Fwd/Back, Left/Right,", "Up/Down ready!", COL_GREEN);
    delay(1100);
}

void imuRunLiveTest() {
    if (!g_imuReady && !imuInit()) {
        uiDrawMessage("IMU Error", "MPU6886 not found!", "", COL_RED);
        delay(1200);
        return;
    }

    bool prevGest = g_handsFreeGestures;
    g_handsFreeGestures = false;

    uint16_t bgMain = uiBg();
    uint16_t prim   = uiPrimary();
    uint16_t sec    = uiSecondary();

    gfx->fillScreen(bgMain);
    uiDrawHeader("Live IMU Test");
    uiDrawFooter("A:ZeroGyro  C:Exit");

    const int cx = 36, cy = 42, r = 24;

    while (true) {
        ImuSample s;
        if (imuRead(s)) {
            gfx->fillRect(cx - r - 2, cy - r - 2, (r + 2) * 2, (r + 2) * 2, bgMain);
            gfx->drawCircle(cx, cy, r, sec);
            gfx->drawFastHLine(cx - r, cy, r * 2 + 1, COL_DARKGRAY);
            gfx->drawFastVLine(cx, cy - r, r * 2 + 1, COL_DARKGRAY);

            int dx = (int)constrain(-s.left * (float)r * 1.4f, -(float)(r - 3), (float)(r - 3));
            int dy = (int)constrain(-s.fwd  * (float)r * 1.4f, -(float)(r - 3), (float)(r - 3));
            gfx->fillCircle(cx + dx, cy + dy, 3, prim);

            gfx->fillRect(68, 16, 90, 52, bgMain);
            gfx->setTextSize(1);
            gfx->setTextColor(uiText(), bgMain);
            gfx->setCursor(70, 18);
            gfx->printf("F/B: %+.2fg", s.fwd);
            gfx->setCursor(70, 30);
            gfx->printf("L/R: %+.2fg", s.left);
            gfx->setCursor(70, 42);
            gfx->printf("U/D: %+.2fg", s.up);
            gfx->setTextColor(prim, bgMain);
            gfx->setCursor(70, 55);
            gfx->printf("G:%+.0f/%+.0f", s.yawRate, s.pitchRate);
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_SHORT || ev == BTN_C_LONG) {
            g_handsFreeGestures = prevGest;
            return;
        }
        if (ev == BTN_A_SHORT) {
            imuZeroGyroBiasOnly();
            halBeep(1800, 20);
        }
        delay(35);
    }
}

// ==============================================================================
// Global Hands-Free Kinetic Gesture Poller
// ==============================================================================
BtnEvent imuPollGesture() {
    if (!g_handsFreeGestures || !g_imuReady) return BTN_NONE;

    static uint32_t s_lastPollMs = 0;
    static uint32_t s_lastFireMs = 0;
    static bool s_latched = false;
    static uint32_t s_backHoldStart = 0;

    uint32_t now = millis();
    if (now - s_lastPollMs < 35) return BTN_NONE;
    s_lastPollMs = now;

    ImuSample s;
    if (!imuRead(s)) return BTN_NONE;

    float thresh = sinf((float)cfg.imuTiltThresh * 0.0174533f);
    if (thresh < 0.22f) thresh = 0.22f;
    float releaseThresh = thresh * 0.55f;

    float absF = fabsf(s.fwd);
    float absL = fabsf(s.left);

    if (absF < releaseThresh && absL < releaseThresh) {
        s_latched = false;
        s_backHoldStart = 0;
        return BTN_NONE;
    }

    // Hold Backward (~750ms) triggers Back / Exit (BTN_C_LONG)
    if (s.fwd < -thresh && absF > absL) {
        if (s_backHoldStart == 0) s_backHoldStart = now;
        if (!s_latched && (now - s_backHoldStart) >= 750) {
            s_latched = true;
            s_lastFireMs = now;
            halResetIdleTimer();
            halBeep(950, 20);
            return BTN_C_LONG;
        }
        return BTN_NONE;
    } else {
        s_backHoldStart = 0;
    }

    if (s_latched || (now - s_lastFireMs) < 380) return BTN_NONE;

    if (absL >= thresh && absL >= absF) {
        s_latched = true;
        s_lastFireMs = now;
        halResetIdleTimer();
        halBeep(1300, 10);
        return (s.left < 0.0f) ? BTN_B_SHORT : BTN_C_SHORT;
    }

    if (s.fwd >= thresh && absF > absL) {
        s_latched = true;
        s_lastFireMs = now;
        halResetIdleTimer();
        halBeep(1700, 14);
        return BTN_A_SHORT;
    }

    return BTN_NONE;
}
