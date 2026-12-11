#include "hal.h"
#include "imu.h"
#include "radar_app.h"
#include <Preferences.h>
#include <WiFi.h>
#include <Wire.h>
#include <sys/time.h>
#include <esp_sleep.h>
#include <driver/gpio.h>

static Arduino_DataBus* s_bus = nullptr;
Arduino_GFX* gfx = nullptr;
DeviceSettings cfg;
bool g_fsReady = false;
bool g_locked = false;
bool g_sleepInhibit = false;
uint32_t g_lastActivityMs = 0;

static Preferences s_prefs;
static bool s_dimmed = false;
static bool s_rtcWireReady = false;

struct BtnTrack {
    uint8_t pin;
    bool down;
    bool longFired;
    uint32_t downMs;
    uint32_t lastChangeMs;
};

static BtnTrack s_btns[3] = {
    { PIN_BTN_A, false, false, 0, 0 },
    { PIN_BTN_B, false, false, 0, 0 },
    { PIN_BTN_C, false, false, 0, 0 }
};

static const uint32_t DEBOUNCE_MS   = 30;
static const uint32_t LONG_PRESS_MS = 550;

static void flushButtons() {
    uint32_t now = millis();
    for (int i = 0; i < 3; i++) {
        bool rawDown = (digitalRead(s_btns[i].pin) == LOW);
        s_btns[i].down = rawDown;
        s_btns[i].longFired = rawDown;
        s_btns[i].downMs = now;
        s_btns[i].lastChangeMs = now;
    }
}

static String hashPathKey(const String& path) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < path.length(); i++) {
        h ^= (uint8_t)path[i];
        h *= 16777619u;
    }
    char buf[12];
    snprintf(buf, sizeof(buf), "p%08lx", (unsigned long)h);
    return String(buf);
}

// =============================================================================
// Customizable UI Color Helpers (automatic legibility protection)
// =============================================================================
uint16_t uiContrastOn(uint16_t c) {
    uint32_t r = ((c >> 11) & 0x1F) * 255 / 31;
    uint32_t g = ((c >> 5) & 0x3F) * 255 / 63;
    uint32_t b = (c & 0x1F) * 255 / 31;
    uint32_t luma = (r * 299 + g * 587 + b * 114) / 1000;
    return (luma > 135) ? COL_BLACK : COL_WHITE;
}

uint16_t uiPrimary() {
    if (cfg.useCustomColors) return COLOR_PALETTE[cfg.colPrimaryIdx % PALETTE_COUNT].rgb565;
    return THEMES[cfg.themeIdx % THEME_COUNT].accent;
}

uint16_t uiSecondary() {
    if (cfg.useCustomColors) return COLOR_PALETTE[cfg.colSecondaryIdx % PALETTE_COUNT].rgb565;
    return THEMES[cfg.themeIdx % THEME_COUNT].accentDim;
}

uint16_t uiBg() {
    if (cfg.useCustomColors) return COLOR_PALETTE[cfg.colBgIdx % PALETTE_COUNT].rgb565;
    return COL_BLACK;
}

uint16_t uiText() {
    uint16_t bg = uiBg();
    uint16_t txt = cfg.useCustomColors ? COLOR_PALETTE[cfg.colTextIdx % PALETTE_COUNT].rgb565 : COL_WHITE;
    if (txt == bg) return uiContrastOn(bg);
    return txt;
}

uint16_t uiCardBg() {
    uint16_t bg = uiBg();
    if (bg == COL_BLACK) return COL_CARD;
    if (uiContrastOn(bg) == COL_BLACK) return 0xDEFB;
    return COL_CHARCOAL;
}

// =============================================================================
// Built-in BM8563 Hardware RTC (SDA=21, SCL=22, 0x51) + NTP Sync
// =============================================================================
static uint8_t bcd2dec(uint8_t b) { return (uint8_t)(((b >> 4) * 10) + (b & 0x0F)); }
static uint8_t dec2bcd(uint8_t d) { return (uint8_t)(((d / 10) << 4) | (d % 10)); }

static int64_t daysFromCivil(int y, unsigned m, unsigned d) {
    y -= (m <= 2) ? 1 : 0;
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

static time_t utcPartsToEpoch(int year, int mon, int day, int hh, int mm, int ss) {
    int64_t days = daysFromCivil(year, (unsigned)mon, (unsigned)day);
    return (time_t)(days * 86400LL + (int64_t)hh * 3600LL + (int64_t)mm * 60LL + (int64_t)ss);
}

static void initRtcBus() {
    if (s_rtcWireReady) return;
    Wire.begin(PIN_RTC_SDA, PIN_RTC_SCL, 100000);
    s_rtcWireReady = true;
}

bool rtcReadFromHardware() {
    initRtcBus();
    Wire.beginTransmission(BM8563_ADDR);
    Wire.write(0x02);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((uint8_t)BM8563_ADDR, (uint8_t)7) != 7) return false;

    uint8_t rSec  = Wire.read();
    uint8_t rMin  = Wire.read();
    uint8_t rHour = Wire.read();
    uint8_t rDay  = Wire.read();
    uint8_t rWday = Wire.read();
    uint8_t rMon  = Wire.read();
    uint8_t rYear = Wire.read();
    (void)rWday;

    if (rSec & 0x80) return false;

    int sec  = bcd2dec(rSec & 0x7F);
    int min  = bcd2dec(rMin & 0x7F);
    int hour = bcd2dec(rHour & 0x3F);
    int day  = bcd2dec(rDay & 0x3F);
    int mon  = bcd2dec(rMon & 0x1F);
    int year = 2000 + bcd2dec(rYear);

    if (year < 2024 || year > 2099 || mon < 1 || mon > 12 || day < 1 || day > 31) {
        return false;
    }

    time_t epoch = utcPartsToEpoch(year, mon, day, hour, min, sec);
    struct timeval tv;
    tv.tv_sec = epoch;
    tv.tv_usec = 0;
    settimeofday(&tv, nullptr);
    return true;
}

bool rtcWriteFromSystem() {
    time_t nowUtc = time(nullptr);
    if (nowUtc < 1700000000L) return false;
    struct tm t;
    gmtime_r(&nowUtc, &t);

    initRtcBus();
    Wire.beginTransmission(BM8563_ADDR);
    Wire.write(0x00);
    Wire.write(0x00);
    Wire.write(0x00);
    if (Wire.endTransmission() != 0) return false;

    Wire.beginTransmission(BM8563_ADDR);
    Wire.write(0x02);
    Wire.write(dec2bcd((uint8_t)t.tm_sec) & 0x7F);
    Wire.write(dec2bcd((uint8_t)t.tm_min));
    Wire.write(dec2bcd((uint8_t)t.tm_hour));
    Wire.write(dec2bcd((uint8_t)t.tm_mday));
    Wire.write((uint8_t)(t.tm_wday & 0x07));
    Wire.write(dec2bcd((uint8_t)(t.tm_mon + 1)));
    Wire.write(dec2bcd((uint8_t)((t.tm_year + 1900) % 100)));
    return (Wire.endTransmission() == 0);
}

bool rtcSyncNTP(uint32_t timeoutMs) {
    if (WiFi.status() != WL_CONNECTED) return false;
    configTime(0, 0, "pool.ntp.org", "time.nist.gov", "time.google.com");
    uint32_t start = millis();
    while ((millis() - start) < timeoutMs) {
        if (time(nullptr) > 1700000000L) {
            rtcWriteFromSystem();
            return true;
        }
        delay(100);
    }
    return false;
}

bool rtcHasValidTime() {
    return (time(nullptr) > 1700000000L);
}

bool rtcGetLocalTime(struct tm* outTm) {
    time_t nowUtc = time(nullptr);
    if (nowUtc < 1700000000L) return false;
    time_t localEpoch = nowUtc + (time_t)cfg.utcOffsetMin * 60L;
    gmtime_r(&localEpoch, outTm);
    return true;
}

String rtcFormatUtcOffset(int16_t mins) {
    char sign = (mins >= 0) ? '+' : '-';
    int absM = abs(mins);
    char buf[16];
    snprintf(buf, sizeof(buf), "UTC%c%02d:%02d", sign, absM / 60, absM % 60);
    return String(buf);
}

// =============================================================================
// Hardware Init, 10-Level Brightness, Buzzer, Battery, Buttons
// =============================================================================
void halInit() {
    gpio_hold_dis((gpio_num_t)PIN_HOLD);
    gpio_deep_sleep_hold_dis();
    pinMode(PIN_HOLD, OUTPUT);
    digitalWrite(PIN_HOLD, HIGH);

    pinMode(PIN_BTN_A, INPUT);
    pinMode(PIN_BTN_B, INPUT);
    pinMode(PIN_BTN_C, INPUT);
    pinMode(PIN_BAT_ADC, INPUT);
    analogReadResolution(12);
    analogSetPinAttenuation(PIN_BAT_ADC, ADC_11db);

    ledcSetup(LEDC_CH_BL, 256, 8);
    ledcAttachPin(TFT_BL, LEDC_CH_BL);
    ledcWrite(LEDC_CH_BL, 0);

    ledcSetup(LEDC_CH_BUZ, 2000, 8);
    ledcAttachPin(PIN_BUZZER, LEDC_CH_BUZ);
    ledcWrite(LEDC_CH_BUZ, 0);

    settingsLoad();
    rtcReadFromHardware();
    imuInit();
    if (cfg.radarEnabled) radarInit();

    g_fsReady = LittleFS.begin(true);
    if (g_fsReady && !LittleFS.exists("/formulas")) {
        LittleFS.mkdir("/formulas");
    }

    s_bus = new Arduino_ESP32SPI(TFT_DC, TFT_CS, TFT_SCLK, TFT_MOSI, GFX_NOT_DEFINED, VSPI);
    gfx = new Arduino_ST7735(
        s_bus, TFT_RST, TFT_ROTATION, false /* IPS=0 */,
        TFT_WIDTH, TFT_HEIGHT,
        TFT_COL_OFS1, TFT_ROW_OFS1, TFT_COL_OFS2, TFT_ROW_OFS2,
        true /* BGR=1 */
    );
    gfx->begin(27000000);
    gfx->fillScreen(uiBg());
    gfx->setTextWrap(false);

    halSetBrightness(cfg.brightness);
    flushButtons();
    halResetIdleTimer();
}

void halSetBrightness(uint8_t pct) {
    if (pct == 0) {
        ledcWrite(LEDC_CH_BL, 0);
        return;
    }
    if (pct > 100) pct = 100;
    uint8_t duty = (uint8_t)(54 + ((uint16_t)pct * 201) / 100);
    ledcWrite(LEDC_CH_BL, duty);
}

void halBeep(uint16_t freq, uint16_t durationMs) {
    if (!cfg.buzzerOn) return;
    ledcWriteTone(LEDC_CH_BUZ, freq);
    delay(durationMs);
    ledcWriteTone(LEDC_CH_BUZ, 0);
}

float halGetBatteryVoltage() {
    uint32_t sum = 0;
    for (int i = 0; i < 8; i++) {
        sum += analogReadMilliVolts(PIN_BAT_ADC);
    }
    return (((float)sum / 8.0f) * 2.0f) / 1000.0f;
}

uint8_t halGetBatteryPercent() {
    float v = halGetBatteryVoltage();
    if (v <= 3.30f) return 0;
    if (v >= 4.18f) return 100;
    return (uint8_t)(((v - 3.30f) / (4.18f - 3.30f)) * 100.0f);
}

void halResetIdleTimer() {
    g_lastActivityMs = millis();
    if (s_dimmed && !g_locked) {
        s_dimmed = false;
        halSetBrightness(cfg.brightness);
    }
}

BtnEvent halPollButtons() {
    uint32_t now = millis();
    for (int i = 0; i < 3; i++) {
        bool rawDown = (digitalRead(s_btns[i].pin) == LOW);
        if (rawDown != s_btns[i].down && (now - s_btns[i].lastChangeMs) >= DEBOUNCE_MS) {
            s_btns[i].lastChangeMs = now;
            if (rawDown) {
                s_btns[i].down = true;
                s_btns[i].longFired = false;
                s_btns[i].downMs = now;
                halResetIdleTimer();
            } else {
                s_btns[i].down = false;
                bool wasLong = s_btns[i].longFired;
                s_btns[i].longFired = false;
                if (!wasLong) {
                    halResetIdleTimer();
                    if (i == 0) return BTN_A_SHORT;
                    if (i == 1) return BTN_B_SHORT;
                    return BTN_C_SHORT;
                }
            }
        } else if (s_btns[i].down && !s_btns[i].longFired && (now - s_btns[i].downMs) >= LONG_PRESS_MS) {
            s_btns[i].longFired = true;
            halResetIdleTimer();
            if (i == 0) return BTN_A_LONG;
            if (i == 1) return BTN_B_LONG;
            return BTN_C_LONG;
        }
    }
    return BTN_NONE;
}

// =============================================================================
// Pocket Lock Screen
// =============================================================================
void halEnterPocketLock() {
    g_locked = true;
    halSetBrightness(15);

    static const char* WDAYS[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char* MONS[12] = { "Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec" };

    auto drawLockFace = [&]() {
        gfx->fillScreen(COL_BLACK);
        gfx->drawRoundRect(8, 4, SCREEN_W - 16, SCREEN_H - 8, 5, uiSecondary());

        struct tm t;
        if (rtcGetLocalTime(&t)) {
            char tb[10];
            snprintf(tb, sizeof(tb), "%02d:%02d", t.tm_hour, t.tm_min);
            gfx->setTextSize(3);
            gfx->setTextColor(uiPrimary(), COL_BLACK);
            gfx->setCursor(35, 11);
            gfx->print(tb);

            char db[24];
            snprintf(db, sizeof(db), "%s %02d %s  %u%%",
                WDAYS[t.tm_wday % 7], t.tm_mday, MONS[t.tm_mon % 12], halGetBatteryPercent());
            gfx->setTextSize(1);
            gfx->setTextColor(COL_GRAY, COL_BLACK);
            int dx = (SCREEN_W - (int)strlen(db) * 6) / 2;
            gfx->setCursor(dx, 41);
            gfx->print(db);
        } else {
            gfx->setTextSize(2);
            gfx->setTextColor(uiPrimary(), COL_BLACK);
            gfx->setCursor(32, 16);
            gfx->print("LOCKED");
            gfx->setTextSize(1);
            gfx->setTextColor(COL_GRAY, COL_BLACK);
            gfx->setCursor(34, 40);
            gfx->printf("Bat:%u%%  No Time", halGetBatteryPercent());
        }

        gfx->setTextSize(1);
        gfx->setTextColor(COL_WHITE, COL_BLACK);
        gfx->setCursor(26, 55);
        gfx->print("Hold Btn A to wake");
    };

    drawLockFace();
    uint32_t lockStart = millis();
    uint32_t lastMinDraw = millis();
    uint32_t holdStart = 0;

    while (g_locked) {
        if (millis() - lastMinDraw > 15000 && holdStart == 0) {
            lastMinDraw = millis();
            drawLockFace();
        }
        if (digitalRead(PIN_BTN_A) == LOW) {
            if (holdStart == 0) holdStart = millis();
            uint32_t held = millis() - holdStart;
            int barW = (int)((held * 100) / 800);
            if (barW > 100) barW = 100;
            gfx->fillRect(30, 67, barW, 3, uiPrimary());
            if (held >= 800) {
                g_locked = false;
                halBeep(1800, 25);
                while (digitalRead(PIN_BTN_A) == LOW) delay(10);
                break;
            }
        } else {
            if (holdStart != 0) {
                holdStart = 0;
                gfx->fillRect(30, 67, 100, 3, COL_BLACK);
            }
            if (cfg.sleepSec > 0 && !g_sleepInhibit && (millis() - lockStart) > 25000) {
                halEnterDeepSleep();
            }
        }
        delay(20);
    }
    halSetBrightness(cfg.brightness);
    flushButtons();
    halResetIdleTimer();
}

// =============================================================================
// Low-Power Cute Animated Screen Saver & Clock
// =============================================================================
void halEnterScreenSaver(bool autoSleepAfter) {
    static const char* WDAYS[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char* MONS[12] = { "Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec" };

    setCpuFrequencyMhz(80);
    halSetBrightness(autoSleepAfter ? 20 : min((uint8_t)50, cfg.brightness));
    gfx->fillScreen(COL_BLACK);

    uint32_t startMs = millis();
    uint32_t lastAnimMs = 0;
    uint16_t frame = 0;
    uint8_t animStyle = 0;
    int prevSec = -1;
    int prevMin = -1;

    static const int16_t STAR_X[6] = { 12, 146, 26, 134, 8, 152 };
    static const int16_t STAR_Y[6] = { 10, 14, 68, 66, 44, 42 };

    auto drawCuteFace = [&](uint16_t f, uint8_t style) {
        gfx->fillRect(8, 14, 48, 52, COL_BLACK);
        int16_t cx = 31;
        int16_t cy = 40 + ((f % 4 < 2) ? 0 : 1);
        uint16_t acc = uiPrimary();

        gfx->drawRoundRect(cx - 19, cy - 16, 38, 30, 8, acc);

        if (style == 0) {
            bool blink = ((f % 14) == 0);
            if (blink) {
                gfx->drawFastHLine(cx - 11, cy - 4, 6, COL_WHITE);
                gfx->drawFastHLine(cx + 5, cy - 4, 6, COL_WHITE);
            } else {
                gfx->fillCircle(cx - 8, cy - 5, 3, COL_WHITE);
                gfx->fillCircle(cx + 8, cy - 5, 3, COL_WHITE);
                gfx->drawPixel(cx - 9, cy - 6, COL_BLACK);
                gfx->drawPixel(cx + 7, cy - 6, COL_BLACK);
            }
            gfx->fillRect(cx - 14, cy + 1, 3, 2, COL_PINK);
            gfx->fillRect(cx + 11, cy + 1, 3, 2, COL_PINK);
            gfx->drawPixel(cx - 3, cy + 3, COL_WHITE);
            gfx->drawPixel(cx - 2, cy + 4, COL_WHITE);
            gfx->drawPixel(cx - 1, cy + 4, COL_WHITE);
            gfx->drawPixel(cx,     cy + 3, COL_WHITE);
            gfx->drawPixel(cx + 1, cy + 4, COL_WHITE);
            gfx->drawPixel(cx + 2, cy + 4, COL_WHITE);
            gfx->drawPixel(cx + 3, cy + 3, COL_WHITE);
        } else {
            gfx->drawFastHLine(cx - 11, cy - 4, 6, COL_WHITE);
            gfx->drawFastHLine(cx + 5, cy - 4, 6, COL_WHITE);
            gfx->drawPixel(cx - 12, cy - 5, COL_WHITE);
            gfx->drawPixel(cx - 5,  cy - 5, COL_WHITE);
            gfx->drawPixel(cx + 4,  cy - 5, COL_WHITE);
            gfx->drawPixel(cx + 11, cy - 5, COL_WHITE);
            gfx->drawCircle(cx, cy + 4, 2, COL_WHITE);

            int zPhase = f % 3;
            gfx->setTextSize(1);
            gfx->setTextColor(uiSecondary(), COL_BLACK);
            gfx->setCursor(cx + 10, cy - 22 - zPhase);
            gfx->print(zPhase == 0 ? "z" : (zPhase == 1 ? "zZ" : "zZz"));
        }

        for (int s = 0; s < 6; s++) {
            bool lit = (((f + s * 3) % 8) < 4);
            gfx->drawPixel(STAR_X[s], STAR_Y[s], lit ? acc : COL_BLACK);
        }
    };

    auto drawClockBlock = [&](bool forceAll) {
        struct tm t;
        bool valid = rtcGetLocalTime(&t);
        if (valid) {
            if (forceAll || t.tm_min != prevMin) {
                prevMin = t.tm_min;
                gfx->fillRect(60, 14, 96, 26, COL_BLACK);
                char hm[8];
                snprintf(hm, sizeof(hm), "%02d:%02d", t.tm_hour, t.tm_min);
                gfx->setTextSize(3);
                gfx->setTextColor(COL_WHITE, COL_BLACK);
                gfx->setCursor(62, 16);
                gfx->print(hm);

                gfx->fillRect(60, 44, 96, 10, COL_BLACK);
                gfx->setTextSize(1);
                gfx->setTextColor(uiPrimary(), COL_BLACK);
                gfx->setCursor(64, 45);
                gfx->printf("%s %02d %s", WDAYS[t.tm_wday % 7], t.tm_mday, MONS[t.tm_mon % 12]);
            }
            if (forceAll || t.tm_sec != prevSec) {
                prevSec = t.tm_sec;
                gfx->setTextSize(1);
                gfx->setTextColor(COL_GRAY, COL_BLACK);
                gfx->setCursor(64, 58);
                gfx->printf(":%02d  Bat:%u%%  ", t.tm_sec, halGetBatteryPercent());
            }
        } else if (forceAll) {
            gfx->setTextSize(2);
            gfx->setTextColor(COL_WHITE, COL_BLACK);
            gfx->setCursor(62, 22);
            gfx->print("--:--");
            gfx->setTextSize(1);
            gfx->setTextColor(COL_GRAY, COL_BLACK);
            gfx->setCursor(62, 44);
            gfx->print("Sync Wi-Fi Time");
            gfx->setCursor(62, 58);
            gfx->printf("Bat:%u%%", halGetBatteryPercent());
        }
    };

    drawCuteFace(0, animStyle);
    drawClockBlock(true);
    gfx->setTextSize(1);
    gfx->setTextColor(COL_DARKGRAY, COL_BLACK);
    gfx->setCursor(20, 72);
    gfx->print("B:Face  A/C:Wake");

    flushButtons();
    while (true) {
        uint32_t now = millis();
        if (now - lastAnimMs >= 400) {
            lastAnimMs = now;
            frame++;
            drawCuteFace(frame, animStyle);
            drawClockBlock(false);
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) {
            animStyle = (animStyle + 1) % 2;
            drawCuteFace(frame, animStyle);
            startMs = now;
        } else if (ev == BTN_A_SHORT || ev == BTN_A_LONG || ev == BTN_C_SHORT || ev == BTN_C_LONG) {
            break;
        }

        if (autoSleepAfter && cfg.sleepSec > 0 && !g_sleepInhibit && (now - startMs) > 45000) {
            setCpuFrequencyMhz(240);
            halEnterDeepSleep();
        }
        delay(25);
    }

    setCpuFrequencyMhz(240);
    halSetBrightness(cfg.brightness);
    flushButtons();
    halResetIdleTimer();
}

void halEnterDeepSleep() {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    gfx->fillScreen(COL_BLACK);
    halSetBrightness(0);
    delay(150);
    gpio_hold_en((gpio_num_t)PIN_HOLD);
    gpio_deep_sleep_hold_en();
    esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BTN_A, 0);
    esp_deep_sleep_start();
}

void halPowerOff() {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    gfx->fillScreen(COL_BLACK);
    halSetBrightness(0);
    delay(150);
    gpio_hold_dis((gpio_num_t)PIN_HOLD);
    gpio_deep_sleep_hold_dis();
    digitalWrite(PIN_HOLD, LOW);
    delay(500);
    halEnterDeepSleep();
}

void halCheckIdleAndSleep() {
    if (cfg.sleepSec == 0 || g_sleepInhibit) return;
    uint32_t idleMs = millis() - g_lastActivityMs;
    uint32_t sleepMs = (uint32_t)cfg.sleepSec * 1000UL;

    if (!s_dimmed && idleMs >= (sleepMs * 3) / 4) {
        s_dimmed = true;
        halSetBrightness(15);
    }
    if (idleMs >= sleepMs) {
        if (cfg.idleMode == IDLE_SCREEN_SAVER) {
            halEnterScreenSaver(true);
        } else if (cfg.idleMode == IDLE_POCKET_LOCK) {
            halEnterPocketLock();
        } else {
            halEnterDeepSleep();
        }
    }
}

static void applyDefaultImuValues() {
    cfg.imuGyroBias[0]  = 0.0f; cfg.imuGyroBias[1]  = 0.0f; cfg.imuGyroBias[2]  = 0.0f;
    cfg.imuCenterAcc[0] = 0.0f; cfg.imuCenterAcc[1] = 0.0f; cfg.imuCenterAcc[2] = 1.0f;
    cfg.imuFwdAxis[0]   = 1.0f; cfg.imuFwdAxis[1]   = 0.0f; cfg.imuFwdAxis[2]   = 0.0f;
    cfg.imuLeftAxis[0]  = 0.0f; cfg.imuLeftAxis[1]  = 1.0f; cfg.imuLeftAxis[2]  = 0.0f;
    cfg.imuUpAxis[0]    = 0.0f; cfg.imuUpAxis[1]    = 0.0f; cfg.imuUpAxis[2]    = 1.0f;
    cfg.imuTiltThresh   = 22;
    cfg.airMouseSpeed   = 2;
    cfg.handsFreeBoot   = false;
}

void settingsLoad() {
    s_prefs.begin("stickstudy", true);
    cfg.wifiSsid        = s_prefs.getString("ssid", "");
    cfg.wifiPass        = s_prefs.getString("pass", "");
    cfg.brightness      = s_prefs.getUChar("bright", 80);
    cfg.themeIdx        = s_prefs.getUChar("theme", 0);
    cfg.useCustomColors = s_prefs.getBool("custCol", false);
    cfg.colPrimaryIdx   = s_prefs.getUChar("cPrim", 0);
    cfg.colSecondaryIdx = s_prefs.getUChar("cSec", 12);
    cfg.colTextIdx      = s_prefs.getUChar("cTxt", 10);
    cfg.colBgIdx        = s_prefs.getUChar("cBg", 15);
    cfg.utcOffsetMin    = s_prefs.getShort("utcMin", 330);
    cfg.kbGridMode      = s_prefs.getBool("kbGrid", true);
    cfg.idleMode        = s_prefs.getUChar("idleMd", IDLE_SCREEN_SAVER);
    cfg.sleepSec        = s_prefs.getUShort("sleepSec", 180);
    cfg.bootWifiAsk     = s_prefs.getBool("bootWifi", true);
    cfg.buzzerOn        = s_prefs.getBool("buzzer", true);
    cfg.pomFocusMin     = s_prefs.getUChar("pomFocus", 25);
    cfg.pomBreakMin     = s_prefs.getUChar("pomBreak", 5);

    String legacyKey    = s_prefs.getString("aiKey", "");
    String legacyMod    = s_prefs.getString("aiMod", "openai/gpt-oss-20b");

    cfg.sttUrl          = s_prefs.getString("sttUrl", "https://api.groq.com/openai/v1/audio/transcriptions");
    cfg.sttKey          = s_prefs.getString("sttKey", legacyKey);
    cfg.sttModel        = s_prefs.getString("sttMod", "whisper-large-v3-turbo");

    cfg.llmUrl          = s_prefs.getString("llmUrl", "https://api.groq.com/openai/v1/chat/completions");
    cfg.llmKey          = s_prefs.getString("llmKey", legacyKey);
    cfg.llmModel        = s_prefs.getString("llmMod", legacyMod);

    cfg.micGain         = s_prefs.getUChar("micGain", 8);
    cfg.micClkPin       = s_prefs.getUChar("micClk", 0);
    cfg.micDataPin      = s_prefs.getUChar("micDat", 34);
    cfg.micChannel      = s_prefs.getUChar("micCh", 1);
    cfg.micDsr16        = s_prefs.getBool("micDsr", true);
    cfg.micMinPeak      = s_prefs.getUShort("micGate", 1200);

    cfg.otaUrl          = s_prefs.getString("otaUrl",
        "https://github.com/IoTHub-ORG/StickStudy-FW/releases/latest/download/StickStudy-m5stack-cplus2-M5Launcher.bin");
    cfg.lastOtaSig      = s_prefs.getString("otaSig", "");
    cfg.autoOtaUpdate   = s_prefs.getBool("autoOta", true);

    applyDefaultImuValues();
    if (s_prefs.getBytesLength("imuBias") == sizeof(cfg.imuGyroBias)) {
        s_prefs.getBytes("imuBias", cfg.imuGyroBias, sizeof(cfg.imuGyroBias));
    }
    if (s_prefs.getBytesLength("imuCent") == sizeof(cfg.imuCenterAcc)) {
        s_prefs.getBytes("imuCent", cfg.imuCenterAcc, sizeof(cfg.imuCenterAcc));
    }
    float axes[9];
    if (s_prefs.getBytesLength("imuAxes") == sizeof(axes)) {
        s_prefs.getBytes("imuAxes", axes, sizeof(axes));
        for (int i = 0; i < 3; i++) {
            cfg.imuFwdAxis[i]  = axes[i];
            cfg.imuLeftAxis[i] = axes[3 + i];
            cfg.imuUpAxis[i]   = axes[6 + i];
        }
    }
    cfg.imuTiltThresh   = s_prefs.getUChar("imuTilt", 22);
    cfg.airMouseSpeed   = s_prefs.getUChar("amSpd", 2);
    cfg.handsFreeBoot   = s_prefs.getBool("hfBoot", false);

    // 60GHz Radar defaults -> Grove port GPIO 32 (TD) & GPIO 33 (PD)
    cfg.radarEnabled    = s_prefs.getBool("radEn", false);
    cfg.radarTdPin      = s_prefs.getUChar("radTd", 32);
    cfg.radarPdPin      = s_prefs.getUChar("radPd", 33);
    cfg.radarActiveLow  = s_prefs.getBool("radALow", true);
    cfg.radarInvertDir  = s_prefs.getBool("radInv", false);
    cfg.radarTrigMode   = s_prefs.getUChar("radTrg", 1);
    cfg.radarAction     = s_prefs.getUChar("radAct", 1);
    cfg.radarCooldownMs = s_prefs.getUShort("radCd", 1500);
    cfg.radarAutoWake   = s_prefs.getBool("radWake", true);
    s_prefs.end();

    if (cfg.themeIdx >= THEME_COUNT) cfg.themeIdx = 0;
    if (cfg.brightness < 10 || cfg.brightness > 100) cfg.brightness = 80;
    if (cfg.colPrimaryIdx >= PALETTE_COUNT) cfg.colPrimaryIdx = 0;
    if (cfg.colSecondaryIdx >= PALETTE_COUNT) cfg.colSecondaryIdx = 12;
    if (cfg.colTextIdx >= PALETTE_COUNT) cfg.colTextIdx = 10;
    if (cfg.colBgIdx >= PALETTE_COUNT) cfg.colBgIdx = 15;
    if (cfg.idleMode > IDLE_SCREEN_SAVER) cfg.idleMode = IDLE_SCREEN_SAVER;
    if (cfg.micGain < 2 || cfg.micGain > 32) cfg.micGain = 8;
    if (cfg.micChannel > 2) cfg.micChannel = 1;
    if (cfg.imuTiltThresh < 12 || cfg.imuTiltThresh > 45) cfg.imuTiltThresh = 22;
    if (cfg.airMouseSpeed < 1 || cfg.airMouseSpeed > 4) cfg.airMouseSpeed = 2;
    if (cfg.radarTrigMode > 3) cfg.radarTrigMode = 1;
    if (cfg.radarAction >= RACT_COUNT) cfg.radarAction = 1;
    if (cfg.radarCooldownMs < 200 || cfg.radarCooldownMs > 10000) cfg.radarCooldownMs = 1500;
}

void settingsSave() {
    s_prefs.begin("stickstudy", false);
    s_prefs.putUChar("bright", cfg.brightness);
    s_prefs.putUChar("theme", cfg.themeIdx);
    s_prefs.putBool("custCol", cfg.useCustomColors);
    s_prefs.putUChar("cPrim", cfg.colPrimaryIdx);
    s_prefs.putUChar("cSec", cfg.colSecondaryIdx);
    s_prefs.putUChar("cTxt", cfg.colTextIdx);
    s_prefs.putUChar("cBg", cfg.colBgIdx);
    s_prefs.putShort("utcMin", cfg.utcOffsetMin);
    s_prefs.putBool("kbGrid", cfg.kbGridMode);
    s_prefs.putUChar("idleMd", cfg.idleMode);
    s_prefs.putUShort("sleepSec", cfg.sleepSec);
    s_prefs.putBool("bootWifi", cfg.bootWifiAsk);
    s_prefs.putBool("buzzer", cfg.buzzerOn);
    s_prefs.putUChar("pomFocus", cfg.pomFocusMin);
    s_prefs.putUChar("pomBreak", cfg.pomBreakMin);
    s_prefs.putUChar("micGain", cfg.micGain);
    s_prefs.putUChar("micClk", cfg.micClkPin);
    s_prefs.putUChar("micDat", cfg.micDataPin);
    s_prefs.putUChar("micCh", cfg.micChannel);
    s_prefs.putBool("micDsr", cfg.micDsr16);
    s_prefs.putUShort("micGate", cfg.micMinPeak);
    s_prefs.putBool("autoOta", cfg.autoOtaUpdate);
    s_prefs.end();
}

void settingsSaveImu() {
    float axes[9];
    for (int i = 0; i < 3; i++) {
        axes[i]     = cfg.imuFwdAxis[i];
        axes[3 + i] = cfg.imuLeftAxis[i];
        axes[6 + i] = cfg.imuUpAxis[i];
    }
    s_prefs.begin("stickstudy", false);
    s_prefs.putBytes("imuBias", cfg.imuGyroBias, sizeof(cfg.imuGyroBias));
    s_prefs.putBytes("imuCent", cfg.imuCenterAcc, sizeof(cfg.imuCenterAcc));
    s_prefs.putBytes("imuAxes", axes, sizeof(axes));
    s_prefs.putUChar("imuTilt", cfg.imuTiltThresh);
    s_prefs.putUChar("amSpd", cfg.airMouseSpeed);
    s_prefs.putBool("hfBoot", cfg.handsFreeBoot);
    s_prefs.end();
}

void settingsResetImu() {
    applyDefaultImuValues();
    settingsSaveImu();
}

void settingsSaveRadar() {
    s_prefs.begin("stickstudy", false);
    s_prefs.putBool("radEn", cfg.radarEnabled);
    s_prefs.putUChar("radTd", cfg.radarTdPin);
    s_prefs.putUChar("radPd", cfg.radarPdPin);
    s_prefs.putBool("radALow", cfg.radarActiveLow);
    s_prefs.putBool("radInv", cfg.radarInvertDir);
    s_prefs.putUChar("radTrg", cfg.radarTrigMode);
    s_prefs.putUChar("radAct", cfg.radarAction);
    s_prefs.putUShort("radCd", cfg.radarCooldownMs);
    s_prefs.putBool("radWake", cfg.radarAutoWake);
    s_prefs.end();
}

void settingsSaveWifi(const String& ssid, const String& pass) {
    cfg.wifiSsid = ssid;
    cfg.wifiPass = pass;
    s_prefs.begin("stickstudy", false);
    s_prefs.putString("ssid", ssid);
    s_prefs.putString("pass", pass);
    s_prefs.end();
}

void settingsClearWifi() {
    settingsSaveWifi("", "");
}

void settingsSaveStt(const String& url, const String& key, const String& model) {
    if (url.length() > 0)   cfg.sttUrl   = url;
    if (key.length() > 0)   cfg.sttKey   = key;
    if (model.length() > 0) cfg.sttModel = model;
    s_prefs.begin("stickstudy", false);
    s_prefs.putString("sttUrl", cfg.sttUrl);
    s_prefs.putString("sttKey", cfg.sttKey);
    s_prefs.putString("sttMod", cfg.sttModel);
    s_prefs.end();
}

void settingsSaveLlm(const String& url, const String& key, const String& model) {
    if (url.length() > 0)   cfg.llmUrl   = url;
    if (key.length() > 0)   cfg.llmKey   = key;
    if (model.length() > 0) cfg.llmModel = model;
    s_prefs.begin("stickstudy", false);
    s_prefs.putString("llmUrl", cfg.llmUrl);
    s_prefs.putString("llmKey", cfg.llmKey);
    s_prefs.putString("llmMod", cfg.llmModel);
    s_prefs.end();
}

void settingsSaveOtaUrl(const String& url) {
    cfg.otaUrl = url;
    s_prefs.begin("stickstudy", false);
    s_prefs.putString("otaUrl", cfg.otaUrl);
    s_prefs.end();
}

void settingsSaveOtaSig(const String& sig) {
    cfg.lastOtaSig = sig;
    s_prefs.begin("stickstudy", false);
    s_prefs.putString("otaSig", cfg.lastOtaSig);
    s_prefs.end();
}

void settingsResetDefaults() {
    s_prefs.begin("stickstudy", false);
    s_prefs.clear();
    s_prefs.end();
    settingsLoad();
    halSetBrightness(cfg.brightness);
}

uint16_t pageMemLoad(const String& path) {
    Preferences p;
    p.begin("pages", true);
    uint16_t pg = p.getUShort(hashPathKey(path).c_str(), 0);
    p.end();
    return pg;
}

void pageMemSave(const String& path, uint16_t page) {
    Preferences p;
    p.begin("pages", false);
    p.putUShort(hashPathKey(path).c_str(), page);
    p.end();
}

std::vector<String> pinsLoadAll() {
    std::vector<String> list;
    Preferences p;
    p.begin("pins", true);
    String raw = p.getString("list", "");
    p.end();
    int start = 0;
    while (start < (int)raw.length()) {
        int sep = raw.indexOf('\n', start);
        if (sep < 0) sep = raw.length();
        String item = raw.substring(start, sep);
        item.trim();
        if (item.length() > 0 && LittleFS.exists(item)) {
            list.push_back(item);
        }
        start = sep + 1;
    }
    return list;
}

static void pinsSaveAll(const std::vector<String>& list) {
    String raw;
    for (size_t i = 0; i < list.size(); i++) {
        if (i > 0) raw += "\n";
        raw += list[i];
    }
    Preferences p;
    p.begin("pins", false);
    p.putString("list", raw);
    p.end();
}

bool pinsIsPinned(const String& path) {
    auto list = pinsLoadAll();
    for (const auto& s : list) {
        if (s == path) return true;
    }
    return false;
}

bool pinsToggle(const String& path) {
    auto list = pinsLoadAll();
    for (size_t i = 0; i < list.size(); i++) {
        if (list[i] == path) {
            list.erase(list.begin() + i);
            pinsSaveAll(list);
            return false;
        }
    }
    if (list.size() < 12) {
        list.push_back(path);
        pinsSaveAll(list);
        return true;
    }
    return false;
}

void pinsRemove(const String& path) {
    auto list = pinsLoadAll();
    for (size_t i = 0; i < list.size(); i++) {
        if (list[i] == path) {
            list.erase(list.begin() + i);
            pinsSaveAll(list);
            return;
        }
    }
}
