#include "ui.h"
#include "hal.h"
#include <WiFi.h>

void uiDrawHeader(const char* title) {
    gfx->fillRect(0, 0, SCREEN_W, HEADER_H, themeAccentDim());
    gfx->drawFastHLine(0, HEADER_H - 1, SCREEN_W, themeAccent());

    gfx->setTextSize(1);
    gfx->setTextColor(COL_WHITE, themeAccentDim());
    gfx->setCursor(3, 2);
    String t(title);
    if (t.length() > 16) t = t.substring(0, 16);
    gfx->print(t);

    // Wi-Fi badge
    int16_t rx = SCREEN_W - 24;
    if (WiFi.status() == WL_CONNECTED || WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA) {
        gfx->setTextColor(COL_GREEN, themeAccentDim());
        gfx->setCursor(rx - 14, 2);
        gfx->print(WiFi.getMode() == WIFI_AP ? "AP" : "WF");
    }

    // Battery icon + percentage bar
    uint8_t pct = halGetBatteryPercent();
    uint16_t bCol = (pct > 35) ? COL_GREEN : (pct > 15 ? COL_YELLOW : COL_RED);
    gfx->drawRect(rx, 2, 18, 7, COL_WHITE);
    gfx->fillRect(rx + 18, 4, 2, 3, COL_WHITE);
    int fillW = (pct * 14) / 100;
    if (fillW < 1 && pct > 0) fillW = 1;
    gfx->fillRect(rx + 2, 4, fillW, 3, bCol);
}

void uiDrawFooter(const char* hint) {
    gfx->fillRect(0, SCREEN_H - FOOTER_H, SCREEN_W, FOOTER_H, COL_DARKGRAY);
    gfx->drawFastHLine(0, SCREEN_H - FOOTER_H, SCREEN_W, themeAccentDim());
    gfx->setTextSize(1);
    gfx->setTextColor(COL_WHITE, COL_DARKGRAY);
    gfx->setCursor(3, SCREEN_H - FOOTER_H + 1);
    String h(hint);
    if (h.length() > 26) h = h.substring(0, 26);
    gfx->print(h);
}

void uiDrawMessage(const char* title, const char* line1, const char* line2, uint16_t color) {
    gfx->fillScreen(COL_BLACK);
    uiDrawHeader(title);
    gfx->setTextSize(1);
    gfx->setTextColor(color, COL_BLACK);
    gfx->setCursor(6, 26);
    gfx->print(line1);
    if (line2 && line2[0] != '\0') {
        gfx->setTextColor(COL_GRAY, COL_BLACK);
        gfx->setCursor(6, 40);
        gfx->print(line2);
    }
}

bool uiConfirmDialog(const char* title, const char* question) {
    gfx->fillScreen(COL_BLACK);
    uiDrawHeader(title);
    gfx->setTextSize(1);
    gfx->setTextColor(COL_YELLOW, COL_BLACK);
    gfx->setCursor(6, 24);
    gfx->print(question);
    gfx->setTextColor(COL_WHITE, COL_BLACK);
    gfx->setCursor(6, 42);
    gfx->print("A: Confirm   C: Cancel");
    uiDrawFooter("A:Yes  C:No");
    while (true) {
        BtnEvent ev = halPollButtons();
        if (ev == BTN_A_SHORT) { halBeep(1600, 25); return true; }
        if (ev == BTN_C_SHORT || ev == BTN_C_LONG || ev == BTN_B_SHORT) return false;
        halCheckIdleAndSleep();
        delay(15);
    }
}

void uiDrawAppIcon(AppId app, int16_t x, int16_t y, uint16_t c) {
    // Crisp 24x24 vector icons sized specifically for 160x82
    switch (app) {
        case APP_OTA:
            // Wi-Fi arcs + upload arrow
            gfx->drawCircle(x + 12, y + 18, 12, c);
            gfx->drawCircle(x + 12, y + 18, 8, c);
            gfx->fillRect(x, y + 15, 25, 16, COL_CARD);
            gfx->fillCircle(x + 12, y + 18, 2, c);
            gfx->drawFastVLine(x + 12, y + 10, 6, COL_WHITE);
            gfx->drawLine(x + 9, y + 13, x + 12, y + 10, COL_WHITE);
            gfx->drawLine(x + 15, y + 13, x + 12, y + 10, COL_WHITE);
            break;

        case APP_FILES:
            // Folder icon
            gfx->drawRoundRect(x + 2, y + 6, 20, 15, 2, c);
            gfx->fillRect(x + 3, y + 4, 8, 3, c);
            gfx->drawFastHLine(x + 5, y + 11, 14, COL_WHITE);
            gfx->drawFastHLine(x + 5, y + 15, 10, COL_GRAY);
            break;

        case APP_CALC:
            // Calculator body + screen + buttons
            gfx->drawRoundRect(x + 4, y + 2, 16, 20, 2, c);
            gfx->fillRect(x + 6, y + 4, 12, 5, themeAccentDim());
            for (int r = 0; r < 3; r++) {
                for (int col = 0; col < 3; col++) {
                    gfx->fillRect(x + 6 + col * 4, y + 11 + r * 3, 2, 2, COL_WHITE);
                }
            }
            break;

        case APP_POMODORO:
            // Stopwatch / Pomodoro clock
            gfx->drawCircle(x + 12, y + 13, 9, c);
            gfx->fillRect(x + 9, y + 2, 6, 2, c);
            gfx->drawFastVLine(x + 12, y + 7, 6, COL_WHITE);
            gfx->drawLine(x + 12, y + 13, x + 16, y + 15, COL_RED);
            break;

        case APP_SETTINGS:
            // Gear icon
            gfx->drawCircle(x + 12, y + 12, 7, c);
            gfx->drawCircle(x + 12, y + 12, 3, COL_WHITE);
            gfx->fillRect(x + 11, y + 2, 2, 3, c);
            gfx->fillRect(x + 11, y + 19, 2, 3, c);
            gfx->fillRect(x + 2, y + 11, 3, 2, c);
            gfx->fillRect(x + 19, y + 11, 3, 2, c);
            break;

        default:
            break;
    }
}

// Bruce / Launcher style 3-button Grid Keyboard (compact 160x82)
bool uiKeyboardInput(const char* title, String& outText, bool maskChars) {
    static const char* PAGE_LOWER[4] = {
        "1234567890",
        "qwertyuiop",
        "asdfghjkl-",
        "zxcvbnm._@"
    };
    static const char* PAGE_UPPER[4] = {
        "!#$%&*?+=#",
        "QWERTYUIOP",
        "ASDFGHJKL_",
        "ZXCVBNM,/:"
    };

    bool upper = false;
    // Indices 0..3 = top action bar [OK, Aa, <, EX], 4..43 = 4x10 keys
    int cursor = 4;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            gfx->fillScreen(COL_BLACK);
            // Input preview bar (y: 0..13)
            gfx->fillRect(0, 0, SCREEN_W, 13, COL_CARD);
            gfx->drawFastHLine(0, 13, SCREEN_W, themeAccent());
            gfx->setTextSize(1);
            gfx->setTextColor(themeAccent(), COL_CARD);
            gfx->setCursor(2, 3);
            gfx->print(title);
            gfx->print(":");

            String disp = outText;
            if (maskChars && disp.length() > 1) {
                for (size_t i = 0; i < disp.length() - 1; i++) disp.setCharAt(i, '*');
            }
            int maxChars = 16;
            if ((int)disp.length() > maxChars) disp = disp.substring(disp.length() - maxChars);
            gfx->setTextColor(COL_WHITE, COL_CARD);
            gfx->print(disp);
            gfx->print("_");

            // Action row (y: 15..27): [OK] [Aa] [DEL] [EX]
            const char* acts[4] = { "OK", upper ? "abc" : "ABC", "DEL", "EX" };
            for (int a = 0; a < 4; a++) {
                int ax = 2 + a * 39;
                bool sel = (cursor == a);
                uint16_t bg = sel ? themeAccent() : COL_DARKGRAY;
                uint16_t fg = sel ? COL_BLACK : COL_WHITE;
                gfx->fillRoundRect(ax, 15, 36, 11, 2, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(ax + 9, 17);
                gfx->print(acts[a]);
            }

            // 4x10 character grid (y: 29..80)
            const char** page = upper ? PAGE_UPPER : PAGE_LOWER;
            for (int r = 0; r < 4; r++) {
                for (int c = 0; c < 10; c++) {
                    int idx = 4 + r * 10 + c;
                    int kx = c * 16;
                    int ky = 29 + r * 13;
                    bool sel = (cursor == idx);
                    uint16_t bg = sel ? themeAccent() : COL_BLACK;
                    uint16_t fg = sel ? COL_BLACK : COL_WHITE;
                    gfx->fillRect(kx + 1, ky, 14, 11, bg);
                    if (!sel) gfx->drawRect(kx + 1, ky, 14, 11, COL_DARKGRAY);
                    gfx->setTextColor(fg, bg);
                    gfx->setCursor(kx + 5, ky + 2);
                    gfx->print(page[r][c]);
                }
            }
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) {
            cursor = (cursor + 1) % 44;
            redraw = true;
        } else if (ev == BTN_B_LONG) {
            cursor = (cursor + 10) % 44;
            redraw = true;
        } else if (ev == BTN_C_SHORT) {
            cursor = (cursor + 43) % 44;
            redraw = true;
        } else if (ev == BTN_C_LONG) {
            return false;
        } else if (ev == BTN_A_LONG) {
            halBeep(1800, 25);
            return true;
        } else if (ev == BTN_A_SHORT) {
            halBeep(1200, 15);
            if (cursor == 0) {
                return true; // OK
            } else if (cursor == 1) {
                upper = !upper;
            } else if (cursor == 2) {
                if (outText.length() > 0) outText.remove(outText.length() - 1);
            } else if (cursor == 3) {
                return false; // EX
            } else {
                int k = cursor - 4;
                int r = k / 10;
                int c = k % 10;
                const char** page = upper ? PAGE_UPPER : PAGE_LOWER;
                if (outText.length() < 64) outText += page[r][c];
            }
            redraw = true;
        }

        halCheckIdleAndSleep();
        delay(12);
    }
}
