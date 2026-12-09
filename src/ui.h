#pragma once
#include <Arduino.h>
#include "config.h"

void uiDrawHeader(const char* title);
void uiDrawFooter(const char* hint);
void uiDrawMessage(const char* title, const char* line1, const char* line2 = "", uint16_t color = COL_WHITE);
bool uiConfirmDialog(const char* title, const char* question);

// Draws 24x24 Launcher-style vector icon at (cx, cy)
void uiDrawAppIcon(AppId app, int16_t x, int16_t y, uint16_t color);

// Bruce / M5Launcher style 3-button on-screen grid keyboard
// Returns true if user pressed OK, false if cancelled (EX / Hold C)
bool uiKeyboardInput(const char* title, String& outText, bool maskChars = false);
