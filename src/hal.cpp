#include "hal.h"
#include <Preferences.h>
#include <WiFi.h>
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

void halInit() {
    // Release any deep-sleep hold on GPIO 4, then latch battery power HIGH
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

    // M5StickC Plus2 backlight driver expects 256 Hz PWM (Timer 0, Ch 0)
    ledcSetup(LEDC_CH_BL, 256, 8);
    ledcAttachPin(TFT_BL, LEDC_CH_BL);
    ledcWrite(LEDC_CH_BL, 0);

    // Buzzer on separate Timer 1 (Ch 2)
    ledcSetup(LEDC_CH_BUZ, 2000, 8);
    ledcAttachPin(PIN_BUZZER, LEDC_CH_BUZ);
    ledcWrite(LEDC_CH_BUZ, 0);

    settingsLoad();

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
    gfx->fillScreen(COL_BLACK);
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
    // Map 1..100% into 56..255 so the Plus2 boost IC never drops out at low brightness
    uint8_t duty = (uint8_t)(56 + ((uint16_t)pct * 199) / 100);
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
    float mv = (float)sum / 8.0f;
    return (mv * 2.0f) / 1000.0f;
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

void halEnterPocketLock() {
    g_locked = true;
    halSetBrightness(15);
    gfx->fillScreen(COL_BLACK);
    gfx->drawRoundRect(16, 18, 128, 46, 5, themeAccentDim());
    gfx->setTextSize(1);
    gfx->setTextColor(themeAccent(), COL_BLACK);
    gfx->setCursor(47, 27);
    gfx->print("POCKET LOCK");
    gfx->setTextColor(COL_GRAY, COL_BLACK);
    gfx->setCursor(26, 43);
    gfx->print("Hold Btn A to wake");

    uint32_t lockStart = millis();
    uint32_t holdStart = 0;
    while (g_locked) {
        if (digitalRead(PIN_BTN_A) == LOW) {
            if (holdStart == 0) holdStart = millis();
            uint32_t held = millis() - holdStart;
            int barW = (int)((held * 100) / 850);
            if (barW > 100) barW = 100;
            gfx->fillRect(30, 56, barW, 3, themeAccent());
            if (held >= 850) {
                g_locked = false;
                halBeep(1800, 30);
                while (digitalRead(PIN_BTN_A) == LOW) delay(10);
                break;
            }
        } else {
            if (holdStart != 0) {
                holdStart = 0;
                gfx->fillRect(30, 56, 100, 3, COL_BLACK);
            }
            if (cfg.sleepSec > 0 && !g_sleepInhibit && (millis() - lockStart) > 20000) {
                halEnterDeepSleep();
            }
        }
        delay(20);
    }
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
    // Keep GPIO 4 power latch HIGH in deep sleep so Btn A wakes on battery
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
        if (cfg.pocketLock) {
            halEnterPocketLock();
        } else {
            halEnterDeepSleep();
        }
    }
}

void settingsLoad() {
    s_prefs.begin("stickstudy", true);
    cfg.wifiSsid    = s_prefs.getString("ssid", "");
    cfg.wifiPass    = s_prefs.getString("pass", "");
    cfg.brightness  = s_prefs.getUChar("bright", 85);
    cfg.themeIdx    = s_prefs.getUChar("theme", 0);
    cfg.sleepSec    = s_prefs.getUShort("sleepSec", 180);
    cfg.pocketLock  = s_prefs.getBool("lockEn", true);
    cfg.bootWifiAsk = s_prefs.getBool("bootWifi", true);
    cfg.buzzerOn    = s_prefs.getBool("buzzer", true);
    cfg.pomFocusMin = s_prefs.getUChar("pomFocus", 25);
    cfg.pomBreakMin = s_prefs.getUChar("pomBreak", 5);
    s_prefs.end();
    if (cfg.themeIdx >= THEME_COUNT) cfg.themeIdx = 0;
    if (cfg.brightness < 15) cfg.brightness = 85;
}

void settingsSave() {
    s_prefs.begin("stickstudy", false);
    s_prefs.putUChar("bright", cfg.brightness);
    s_prefs.putUChar("theme", cfg.themeIdx);
    s_prefs.putUShort("sleepSec", cfg.sleepSec);
    s_prefs.putBool("lockEn", cfg.pocketLock);
    s_prefs.putBool("bootWifi", cfg.bootWifiAsk);
    s_prefs.putBool("buzzer", cfg.buzzerOn);
    s_prefs.putUChar("pomFocus", cfg.pomFocusMin);
    s_prefs.putUChar("pomBreak", cfg.pomBreakMin);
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
