#pragma once
#include <Arduino.h>
#include "config.h"

struct ImuSample {
    float ax, ay, az;   // Accelerometer in g
    float gx, gy, gz;   // Gyroscope in deg/s (bias-corrected)
    float fwd;          // Projected Forward (+Fwd, -Back) in g
    float left;         // Projected Left (+Left, -Right) in g
    float up;           // Projected Up (+Up, -Down) in g
    float yawRate;      // Calibrated Left/Right angular rate (deg/s)
    float pitchRate;    // Calibrated Up/Down angular rate (deg/s)
};

extern bool g_imuReady;
extern bool g_handsFreeGestures;

bool imuInit();
bool imuRead(ImuSample& out);
void imuZeroGyroBiasOnly();

enum ImuCalTarget : uint8_t {
    CAL_CENTER = 0,
    CAL_FORWARD,
    CAL_BACKWARD,
    CAL_LEFT,
    CAL_UP
};

bool imuRunCalibrateStep(ImuCalTarget target);
void imuRunCalibrateWizard();
void imuRunLiveTest();

// Global Hands-Free Kinetic Gesture Poller
BtnEvent imuPollGesture();
