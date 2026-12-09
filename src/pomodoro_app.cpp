#include "pomodoro_app.h"
#include "hal.h"
#include "ui.h"

void appPomodoroRun() {
    static const uint8_t FOCUS_PRESETS[4] = { 10, 15, 25, 45 };
    int presetIdx = 2;
    for (int i = 0; i < 4; i++) {
        if (FOCUS_PRESETS[i] == cfg.pomFocusMin) presetIdx = i;
    }

    bool isBreak = false;
    bool running = false;
    uint16_t sessionsDone = 0;
    uint32_t totalSec = (uint32_t)FOCUS_PRESETS[presetIdx] * 60UL;
    uint32_t remSec = totalSec;
    uint32_t lastTickMs = millis();
    bool redraw = true;

    while (true) {
        g_sleepInhibit = running;

        if (running && (millis() - lastTickMs >= 1000)) {
            lastTickMs += 1000;
            if (remSec > 0) {
                remSec--;
                redraw = true;
            }
            if (remSec == 0) {
                running = false;
                // Alert chime
                for (int b = 0; b < 3; b++) {
                    halBeep(isBreak ? 1400 : 2200, 120);
                    delay(100);
                }
                if (!isBreak) sessionsDone++;
                isBreak = !isBreak;
                totalSec = (uint32_t)(isBreak ? cfg.pomBreakMin : FOCUS_PRESETS[presetIdx]) * 60UL;
                remSec = totalSec;
                redraw = true;
            }
        }

        if (redraw) {
            redraw = false;
            gfx->fillScreen(COL_BLACK);
            uiDrawHeader(isBreak ? "Pomodoro: BREAK" : "Pomodoro: FOCUS");

            // Big countdown MM:SS
            uint16_t mm = remSec / 60;
            uint16_t ss = remSec % 60;
            char tbuf[12];
            snprintf(tbuf, sizeof(tbuf), "%02u:%02u", mm, ss);

            gfx->setTextSize(3);
            gfx->setTextColor(running ? themeAccent() : COL_WHITE, COL_BLACK);
            gfx->setCursor(35, 19);
            gfx->print(tbuf);

            // Session status
            gfx->setTextSize(1);
            gfx->setTextColor(COL_GRAY, COL_BLACK);
            gfx->setCursor(6, 48);
            gfx->printf("%s  Done:%u  [%um/%um]",
                running ? "RUN  " : "PAUSE",
                sessionsDone,
                FOCUS_PRESETS[presetIdx],
                cfg.pomBreakMin);

            // Progress bar
            gfx->drawRect(6, 60, SCREEN_W - 12, 7, themeAccentDim());
            uint32_t elapsed = (totalSec > remSec) ? (totalSec - remSec) : 0;
            int barW = totalSec ? (int)((elapsed * (SCREEN_W - 16)) / totalSec) : 0;
            gfx->fillRect(8, 62, barW, 3, isBreak ? COL_GREEN : themeAccent());

            uiDrawFooter("A:Run B:Preset C:Rst/Ex");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_A_SHORT) {
            running = !running;
            lastTickMs = millis();
            halBeep(running ? 1800 : 1000, 25);
            redraw = true;
        } else if (ev == BTN_B_SHORT) {
            if (!running) {
                presetIdx = (presetIdx + 1) % 4;
                cfg.pomFocusMin = FOCUS_PRESETS[presetIdx];
                settingsSave();
                isBreak = false;
                totalSec = (uint32_t)cfg.pomFocusMin * 60UL;
                remSec = totalSec;
                redraw = true;
            } else {
                // Skip to next phase
                isBreak = !isBreak;
                totalSec = (uint32_t)(isBreak ? cfg.pomBreakMin : FOCUS_PRESETS[presetIdx]) * 60UL;
                remSec = totalSec;
                redraw = true;
            }
        } else if (ev == BTN_C_SHORT) {
            running = false;
            totalSec = (uint32_t)(isBreak ? cfg.pomBreakMin : FOCUS_PRESETS[presetIdx]) * 60UL;
            remSec = totalSec;
            redraw = true;
        } else if (ev == BTN_C_LONG) {
            g_sleepInhibit = false;
            return;
        }

        halCheckIdleAndSleep();
        delay(15);
    }
}
