#include "ui.h"
#include "hal.h"
#include <WiFi.h>

void uiDrawHeader(const char* title) {
    uint16_t hdrBg = uiSecondary();
    uint16_t hdrFg = uiContrastOn(hdrBg);
    gfx->fillRect(0, 0, SCREEN_W, HEADER_H, hdrBg);
    gfx->drawFastHLine(0, HEADER_H - 1, SCREEN_W, uiPrimary());

    struct tm t;
    bool hasTime = rtcGetLocalTime(&t);
    bool hasWifi = (WiFi.status() == WL_CONNECTED || WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA);

    int16_t rx = SCREEN_W - 22;
    int16_t rightEdge = rx - 2;

    if (hasTime) {
        char hm[6];
        snprintf(hm, sizeof(hm), "%02d:%02d", t.tm_hour, t.tm_min);
        rightEdge -= 32;
        gfx->setTextSize(1);
        gfx->setTextColor(hdrFg, hdrBg);
        gfx->setCursor(rightEdge, 2);
        gfx->print(hm);
    } else if (hasWifi) {
        rightEdge -= 14;
        gfx->setTextSize(1);
        gfx->setTextColor(COL_GREEN, hdrBg);
        gfx->setCursor(rightEdge, 2);
        gfx->print(WiFi.getMode() == WIFI_AP ? "AP" : "WF");
    }

    int maxChars = (rightEdge - 5) / 6;
    if (maxChars < 6) maxChars = 6;
    String sTitle(title);
    if ((int)sTitle.length() > maxChars) sTitle = sTitle.substring(0, maxChars);
    gfx->setTextSize(1);
    gfx->setTextColor(hdrFg, hdrBg);
    gfx->setCursor(3, 2);
    gfx->print(sTitle);

    uint8_t pct = halGetBatteryPercent();
    uint16_t bCol = (pct > 35) ? COL_GREEN : (pct > 15 ? COL_YELLOW : COL_RED);
    gfx->drawRect(rx, 2, 18, 7, hdrFg);
    gfx->fillRect(rx + 18, 4, 2, 3, hdrFg);
    int fillW = (pct * 14) / 100;
    if (fillW < 1 && pct > 0) fillW = 1;
    gfx->fillRect(rx + 2, 4, fillW, 3, bCol);
}

void uiDrawFooter(const char* hint) {
    uint16_t fBg = uiCardBg();
    uint16_t fFg = uiContrastOn(fBg);
    gfx->fillRect(0, SCREEN_H - FOOTER_H, SCREEN_W, FOOTER_H, fBg);
    gfx->drawFastHLine(0, SCREEN_H - FOOTER_H, SCREEN_W, uiSecondary());
    gfx->setTextSize(1);
    gfx->setTextColor(fFg, fBg);
    gfx->setCursor(3, SCREEN_H - FOOTER_H + 1);
    String h(hint);
    if (h.length() > 26) h = h.substring(0, 26);
    gfx->print(h);
}

void uiDrawMessage(const char* title, const char* line1, const char* line2, uint16_t color) {
    gfx->fillScreen(uiBg());
    uiDrawHeader(title);
    gfx->setTextSize(1);
    gfx->setTextColor(color, uiBg());
    gfx->setCursor(6, 26);
    gfx->print(line1);
    if (line2 && line2[0] != '\0') {
        gfx->setTextColor(COL_GRAY, uiBg());
        gfx->setCursor(6, 40);
        gfx->print(line2);
    }
}

bool uiConfirmDialog(const char* title, const char* question) {
    gfx->fillScreen(uiBg());
    uiDrawHeader(title);
    gfx->setTextSize(1);
    gfx->setTextColor(COL_YELLOW, uiBg());
    gfx->setCursor(6, 24);
    gfx->print(question);
    gfx->setTextColor(uiText(), uiBg());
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
    uint16_t cardBg = uiCardBg();
    uint16_t fg = uiContrastOn(cardBg);
    switch (app) {
        case APP_OTA:
            gfx->drawCircle(x + 12, y + 19, 9, c);
            gfx->drawCircle(x + 12, y + 19, 5, c);
            gfx->fillRect(x + 2, y + 17, 21, 7, cardBg);
            gfx->fillCircle(x + 12, y + 20, 2, c);
            gfx->drawFastVLine(x + 12, y + 2, 7, fg);
            gfx->drawLine(x + 9, y + 5, x + 12, y + 2, fg);
            gfx->drawLine(x + 15, y + 5, x + 12, y + 2, fg);
            break;

        case APP_FILES:
            gfx->drawRoundRect(x + 2, y + 6, 20, 15, 2, c);
            gfx->fillRect(x + 3, y + 4, 8, 3, c);
            gfx->drawFastHLine(x + 5, y + 11, 14, fg);
            gfx->drawFastHLine(x + 5, y + 15, 10, COL_GRAY);
            break;


        case APP_AI:
            // Microphone + AI sparkle icon
            gfx->drawRoundRect(x + 8, y + 3, 8, 12, 3, c);
            gfx->drawFastVLine(x + 12, y + 15, 5, fg);
            gfx->drawFastHLine(x + 8, y + 20, 9, fg);
            gfx->drawFastHLine(x + 18, y + 5, 5, COL_YELLOW);
            gfx->drawFastVLine(x + 20, y + 3, 5, COL_YELLOW);
            break;

        
        case APP_RADAR:
            gfx->drawCircle(x + 12, y + 12, 9, fg);
            gfx->drawCircle(x + 12, y + 12, 5, uiSecondary());
            gfx->fillCircle(x + 12, y + 12, 2, COL_GREEN);
            gfx->drawLine(x + 12, y + 12, x + 19, y + 6, COL_YELLOW);
            break;
        
        
        case APP_AIRMOUSE:
            // Wireless Air Mouse + gyro tilt arc icon
            gfx->drawRoundRect(x + 7, y + 4, 10, 15, 4, fg);
            gfx->drawFastVLine(x + 12, y + 4, 6, fg);
            gfx->drawFastHLine(x + 7, y + 10, 10, fg);
            gfx->drawPixel(x + 4, y + 8, COL_YELLOW);
            gfx->drawPixel(x + 3, y + 11, COL_YELLOW);
            gfx->drawPixel(x + 4, y + 14, COL_YELLOW);
            gfx->drawPixel(x + 19, y + 8, COL_YELLOW);
            gfx->drawPixel(x + 20, y + 11, COL_YELLOW);
            gfx->drawPixel(x + 19, y + 14, COL_YELLOW);
            break;

        case APP_ROUTINE:
            gfx->drawRoundRect(x + 3, y + 3, 18, 19, 2, c);
            gfx->fillRect(x + 8, y + 1, 8, 3, c);
            gfx->fillRect(x + 6, y + 8, 3, 3, COL_GREEN);
            gfx->drawFastHLine(x + 11, y + 9, 7, fg);
            gfx->fillRect(x + 6, y + 13, 3, 3, COL_GREEN);
            gfx->drawFastHLine(x + 11, y + 14, 7, fg);
            gfx->drawRect(x + 6, y + 18, 3, 3, fg);
            gfx->drawFastHLine(x + 11, y + 19, 6, COL_GRAY);
            break;

        case APP_CALC:
            gfx->drawRoundRect(x + 4, y + 2, 16, 20, 2, c);
            gfx->fillRect(x + 6, y + 4, 12, 5, uiSecondary());
            for (int r = 0; r < 3; r++) {
                for (int col = 0; col < 3; col++) {
                    gfx->fillRect(x + 6 + col * 4, y + 11 + r * 3, 2, 2, fg);
                }
            }
            break;

        case APP_POMODORO:
            gfx->drawCircle(x + 12, y + 13, 9, c);
            gfx->fillRect(x + 9, y + 2, 6, 2, c);
            gfx->drawFastVLine(x + 12, y + 7, 6, fg);
            gfx->drawLine(x + 12, y + 13, x + 16, y + 15, COL_RED);
            break;

        case APP_CLOCK:
            gfx->drawCircle(x + 12, y + 12, 9, c);
            gfx->drawFastVLine(x + 12, y + 6, 6, fg);
            gfx->drawFastHLine(x + 12, y + 12, 5, fg);
            gfx->fillCircle(x + 12, y + 12, 1, c);
            break;

        case APP_SETTINGS:
            gfx->drawCircle(x + 12, y + 12, 7, c);
            gfx->drawCircle(x + 12, y + 12, 3, fg);
            gfx->fillRect(x + 11, y + 2, 2, 3, c);
            gfx->fillRect(x + 11, y + 19, 2, 3, c);
            gfx->fillRect(x + 2, y + 11, 3, 2, c);
            gfx->fillRect(x + 19, y + 11, 3, 2, c);
            break;

        default:
            break;
    }
}

bool uiKeyboardInput(const char* title, String& outText, bool maskChars) {
    static const char* PAGE_LOWER[4] = {
        "1234567890",
        "qwertyuiop",
        "asdfghjkl-",
        "zxcvbnm._ "
    };
    static const char* PAGE_UPPER[4] = {
        "!@#$%&*?+=",
        "QWERTYUIOP",
        "ASDFGHJKL_",
        "ZXCVBNM,: "
    };

    bool upper = false;
    int row = 1; // 0 = Action row (4 cols), 1..4 = Char rows (10 cols)
    int col = 0;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            uint16_t cBg = uiCardBg();
            uint16_t prim = uiPrimary();
            uint16_t primFg = uiContrastOn(prim);
            uint16_t txtFg = uiText();

            gfx->fillScreen(bgMain);

            gfx->fillRect(0, 0, SCREEN_W, 13, cBg);
            gfx->drawFastHLine(0, 13, SCREEN_W, prim);
            gfx->setTextSize(1);
            gfx->setTextColor(prim, cBg);
            gfx->setCursor(2, 3);
            gfx->print(title);
            gfx->print(":");

            String disp = outText;
            if (maskChars && disp.length() > 1) {
                for (size_t i = 0; i < disp.length() - 1; i++) disp.setCharAt(i, '*');
            }
            int maxChars = 14;
            if ((int)disp.length() > maxChars) disp = disp.substring(disp.length() - maxChars);
            gfx->setTextColor(uiContrastOn(cBg), cBg);
            gfx->print(disp);
            gfx->print("_");

            gfx->setTextColor(COL_GRAY, cBg);
            gfx->setCursor(SCREEN_W - 14, 3);
            gfx->print(cfg.kbGridMode ? "2D" : "1D");

            const char* acts[4] = { "OK", upper ? "abc" : "ABC", "DEL", "EX" };
            for (int a = 0; a < 4; a++) {
                int ax = 2 + a * 39;
                bool sel = (row == 0 && col == a);
                uint16_t bg = sel ? prim : cBg;
                uint16_t fg = sel ? primFg : uiContrastOn(cBg);
                gfx->fillRoundRect(ax, 15, 36, 11, 2, bg);
                gfx->setTextColor(fg, bg);
                int tx = ax + (36 - (int)strlen(acts[a]) * 6) / 2;
                gfx->setCursor(tx, 17);
                gfx->print(acts[a]);
            }

            const char** page = upper ? PAGE_UPPER : PAGE_LOWER;
            for (int r = 0; r < 4; r++) {
                for (int c = 0; c < 10; c++) {
                    int kx = c * 16;
                    int ky = 29 + r * 13;
                    bool sel = (row == (r + 1) && col == c);
                    uint16_t bg = sel ? prim : bgMain;
                    uint16_t fg = sel ? primFg : txtFg;
                    gfx->fillRect(kx + 1, ky, 14, 11, bg);
                    if (!sel) gfx->drawRect(kx + 1, ky, 14, 11, uiSecondary());
                    gfx->setTextColor(fg, bg);
                    char ch = page[r][c];
                    if (ch == ' ') {
                        gfx->drawFastHLine(kx + 4, ky + 8, 8, fg);
                        gfx->drawFastVLine(kx + 4, ky + 6, 3, fg);
                        gfx->drawFastVLine(kx + 11, ky + 6, 3, fg);
                    } else {
                        gfx->setCursor(kx + 5, ky + 2);
                        gfx->print(ch);
                    }
                }
            }
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_LONG) {
            return false;
        } else if (ev == BTN_A_LONG) {
            halBeep(1800, 25);
            return true;
        } else if (ev == BTN_A_SHORT) {
            halBeep(1200, 15);
            if (row == 0) {
                if (col == 0) return true;
                if (col == 1) upper = !upper;
                if (col == 2 && outText.length() > 0) outText.remove(outText.length() - 1);
                if (col == 3) return false;
            } else {
                const char** page = upper ? PAGE_UPPER : PAGE_LOWER;
                if (outText.length() < 64) outText += page[row - 1][col];
            }
            redraw = true;
        } else if (cfg.kbGridMode) {
            // Bruce / Launcher 2D Grid: Btn B = Horizontal, Btn C = Vertical
            int maxCols = (row == 0) ? 4 : 10;
            if (ev == BTN_B_SHORT) {
                col = (col + 1) % maxCols;
                redraw = true;
            } else if (ev == BTN_B_LONG) {
                col = (col + maxCols - 1) % maxCols;
                redraw = true;
            } else if (ev == BTN_C_SHORT) {
                if (row == 0) {
                    row = 1;
                    col = (col * 10) / 4;
                } else if (row == 4) {
                    row = 0;
                    col = (col * 4) / 10;
                } else {
                    row++;
                }
                redraw = true;
            }
        } else {
            int linear = (row == 0) ? col : (4 + (row - 1) * 10 + col);
            if (ev == BTN_B_SHORT) { linear = (linear + 1) % 44; redraw = true; }
            else if (ev == BTN_B_LONG) { linear = (linear + 10) % 44; redraw = true; }
            else if (ev == BTN_C_SHORT) { linear = (linear + 43) % 44; redraw = true; }
            if (redraw) {
                if (linear < 4) { row = 0; col = linear; }
                else { row = 1 + (linear - 4) / 10; col = (linear - 4) % 10; }
            }
        }

        halCheckIdleAndSleep();
        delay(12);
    }
}
