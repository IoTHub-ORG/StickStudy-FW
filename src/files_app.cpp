#include "files_app.h"
#include "hal.h"
#include "ui.h"
#include <TJpg_Decoder.h>
#include <vector>
#include <algorithm>

struct FileEntry {
    String path;
    String name;
    size_t size;
    bool isImg;
    bool isPinned;
};

// =============================================================================
// UTF-8 Sanitizer: converts PDF/Unicode math symbols into clean 7-bit ASCII
// =============================================================================
static String sanitizeText(const String& raw) {
    String out;
    out.reserve(raw.length());
    size_t i = 0;
    size_t n = raw.length();

    while (i < n) {
        uint8_t c = (uint8_t)raw[i];
        if (c == '\r') { i++; continue; }
        if (c == '\t') { out += "  "; i++; continue; }
        if (c == '\n' || (c >= 32 && c <= 126)) {
            out += (char)c;
            i++;
            continue;
        }
        // 2-byte UTF-8
        if ((c & 0xE0) == 0xC0 && i + 1 < n) {
            uint8_t c2 = (uint8_t)raw[i + 1];
            uint16_t cp = ((c & 0x1F) << 6) | (c2 & 0x3F);
            switch (cp) {
                case 0x00A0: out += ' ';     break;
                case 0x00B0: out += "deg";   break;
                case 0x00B1: out += "+/-";   break;
                case 0x00B2: out += "^2";    break;
                case 0x00B3: out += "^3";    break;
                case 0x00B5: out += "u";     break;
                case 0x00D7: out += '*';     break;
                case 0x00F7: out += '/';     break;
                case 0x03B1: out += "alpha"; break;
                case 0x03B2: out += "beta";  break;
                case 0x03B3: out += "gamma"; break;
                case 0x0394: out += "d";     break;
                case 0x03B8: out += "theta"; break;
                case 0x03BB: out += "lam";   break;
                case 0x03C0: out += "pi";    break;
                case 0x03C6: out += "phi";   break;
                case 0x03C9: out += "w";     break;
                case 0x03A9: out += "Ohm";   break;
                default: break;
            }
            i += 2;
            continue;
        }
        // 3-byte UTF-8
        if ((c & 0xF0) == 0xE0 && i + 2 < n) {
            uint8_t c2 = (uint8_t)raw[i + 1];
            uint8_t c3 = (uint8_t)raw[i + 2];
            uint32_t cp = ((c & 0x0F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F);
            switch (cp) {
                case 0x2013: case 0x2014: case 0x2212: out += '-'; break;
                case 0x2018: case 0x2019: out += '\''; break;
                case 0x201C: case 0x201D: out += '"';  break;
                case 0x2022: out += '*';    break;
                case 0x2026: out += "...";  break;
                case 0x2192: out += "->";   break;
                case 0x2190: out += "<-";   break;
                case 0x221A: out += "sqrt"; break;
                case 0x221E: out += "inf";  break;
                case 0x2248: out += "~=";   break;
                case 0x2260: out += "!=";   break;
                case 0x2264: out += "<=";   break;
                case 0x2265: out += ">=";   break;
                default: break;
            }
            i += 3;
            continue;
        }
        if ((c & 0xF8) == 0xF0 && i + 3 < n) { i += 4; continue; }
        i++;
    }
    return out;
}

// =============================================================================
// Pro Pan & Zoom JPEG Viewer (TJpgDec optical scale + 2x digital zoom + minimap)
// =============================================================================
static int16_t s_panX = 0;
static int16_t s_panY = 0;
static uint8_t s_digZoom = 1;

static bool jpgPanCallback(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
    if (s_digZoom == 1) {
        int16_t sx = x - s_panX;
        int16_t sy = y - s_panY;

        if (sx + (int16_t)w <= 0 || sx >= SCREEN_W || sy >= SCREEN_H) {
            return (sy < SCREEN_H);
        }
        if (sy + (int16_t)h <= 0) return true;

        if (sx >= 0 && sy >= 0 && sx + (int16_t)w <= SCREEN_W && sy + (int16_t)h <= SCREEN_H) {
            gfx->draw16bitRGBBitmap(sx, sy, bitmap, w, h);
            return true;
        }

        int16_t x0 = (sx < 0) ? -sx : 0;
        int16_t y0 = (sy < 0) ? -sy : 0;
        int16_t x1 = (sx + (int16_t)w > SCREEN_W) ? (SCREEN_W - sx) : (int16_t)w;
        int16_t y1 = (sy + (int16_t)h > SCREEN_H) ? (SCREEN_H - sy) : (int16_t)h;
        int16_t vw = x1 - x0;
        int16_t vh = y1 - y0;
        if (vw <= 0 || vh <= 0) return true;

        static uint16_t clipBuf[256];
        if (vw * vh <= 256) {
            for (int16_t row = 0; row < vh; row++) {
                memcpy(&clipBuf[row * vw], &bitmap[(y0 + row) * w + x0], vw * sizeof(uint16_t));
            }
            gfx->draw16bitRGBBitmap(sx + x0, sy + y0, clipBuf, vw, vh);
        } else {
            for (int16_t row = 0; row < vh; row++) {
                gfx->draw16bitRGBBitmap(sx + x0, sy + y0 + row, &bitmap[(y0 + row) * w + x0], vw, 1);
            }
        }
        return true;
    }

    // 2x Digital Magnification path
    int16_t sx = x * 2 - s_panX;
    int16_t sy = y * 2 - s_panY;
    int16_t dw = w * 2;
    int16_t dh = h * 2;

    if (sx + dw <= 0 || sx >= SCREEN_W || sy >= SCREEN_H) {
        return (sy < SCREEN_H);
    }
    if (sy + dh <= 0) return true;

    static uint16_t rowBuf[320];
    for (int16_t r = 0; r < (int16_t)h; r++) {
        int16_t outY0 = sy + r * 2;
        if (outY0 >= SCREEN_H) break;
        if (outY0 + 1 < 0) continue;

        int16_t startX = (sx < 0) ? 0 : sx;
        int16_t endX = (sx + dw > SCREEN_W) ? SCREEN_W : (sx + dw);
        int16_t span = endX - startX;
        if (span <= 0) continue;

        for (int16_t px = startX; px < endX; px++) {
            int16_t srcCol = (px - sx) >> 1;
            rowBuf[px - startX] = bitmap[r * w + srcCol];
        }
        if (outY0 >= 0 && outY0 < SCREEN_H) {
            gfx->draw16bitRGBBitmap(startX, outY0, rowBuf, span, 1);
        }
        if (outY0 + 1 >= 0 && outY0 + 1 < SCREEN_H) {
            gfx->draw16bitRGBBitmap(startX, outY0 + 1, rowBuf, span, 1);
        }
    }
    return true;
}

struct ZoomStep {
    uint8_t jpgScale;
    uint8_t digZoom;
    const char* label;
};

static void openImageViewer(const FileEntry& fe) {
    TJpgDec.setSwapBytes(false);
    TJpgDec.setCallback(jpgPanCallback);

    uint16_t rawW = 0, rawH = 0;
    if (TJpgDec.getFsJpgSize(&rawW, &rawH, fe.path.c_str(), LittleFS) != JDR_OK || rawW == 0) {
        uiDrawMessage("Image Error", "Not a baseline JPG!", "Re-upload via OTA", COL_RED);
        delay(1500);
        return;
    }

    // Build zoom ladder from Fit-Screen up to native HD + 2x magnify
    std::vector<ZoomStep> levels;
    if (rawW > 640 || rawH > 328) levels.push_back({ 8, 1, "FIT" });
    if (rawW > 320 || rawH > 164) levels.push_back({ 4, 1, (levels.empty() ? "FIT" : "2x") });
    if (rawW > 160 || rawH > 82)  levels.push_back({ 2, 1, (levels.empty() ? "FIT" : "MED") });
    levels.push_back({ 1, 1, (levels.empty() ? "1x" : "MAX") });
    levels.push_back({ 1, 2, "2x+" });

    int zIdx = 0;
    int mode = 0; // 0=ZOOM, 1=PAN-X, 2=PAN-Y
    s_panX = 0;
    s_panY = 0;
    bool showHud = true;
    bool redraw = true;

    while (true) {
        const auto& z = levels[zIdx];
        uint16_t effW = (rawW / z.jpgScale) * z.digZoom;
        uint16_t effH = (rawH / z.jpgScale) * z.digZoom;
        int16_t maxPanX = (effW > SCREEN_W) ? (effW - SCREEN_W) : 0;
        int16_t maxPanY = (effH > SCREEN_H) ? (effH - SCREEN_H) : 0;

        if (s_panX < 0) s_panX = 0;
        if (s_panY < 0) s_panY = 0;
        if (s_panX > maxPanX) s_panX = maxPanX;
        if (s_panY > maxPanY) s_panY = maxPanY;

        if (redraw) {
            redraw = false;
            gfx->fillScreen(COL_BLACK);
            TJpgDec.setJpgScale(z.jpgScale);
            s_digZoom = z.digZoom;

            int16_t drawPanX = (effW < SCREEN_W) ? -((SCREEN_W - (int16_t)effW) / 2) : s_panX;
            int16_t drawPanY = (effH < SCREEN_H) ? -((SCREEN_H - (int16_t)effH) / 2) : s_panY;
            int16_t savedX = s_panX, savedY = s_panY;
            s_panX = drawPanX;
            s_panY = drawPanY;
            TJpgDec.drawFsJpg(0, 0, fe.path.c_str(), LittleFS);
            s_panX = savedX;
            s_panY = savedY;

            if (showHud) {
                const char* mStr = (mode == 0) ? "ZOOM" : (mode == 1 ? "PAN-X" : "PAN-Y");
                gfx->fillRect(0, 0, 88, 11, COL_BLACK);
                gfx->drawRect(0, 0, 88, 11, uiSecondary());
                gfx->setTextSize(1);
                gfx->setTextColor(uiPrimary(), COL_BLACK);
                gfx->setCursor(3, 2);
                gfx->printf("%s %s", mStr, z.label);

                // Top-right minimap showing current viewport on zoomed diagram
                if (maxPanX > 0 || maxPanY > 0) {
                    const int16_t mw = 28, mh = 16;
                    const int16_t mx = SCREEN_W - mw - 2, my = 2;
                    gfx->fillRect(mx, my, mw, mh, COL_BLACK);
                    gfx->drawRect(mx, my, mw, mh, COL_GRAY);
                    int16_t vw = std::max<int16_t>(4, (int16_t)((int32_t)SCREEN_W * (mw - 2) / effW));
                    int16_t vh = std::max<int16_t>(3, (int16_t)((int32_t)SCREEN_H * (mh - 2) / effH));
                    int16_t vx = mx + 1 + (int16_t)((int32_t)s_panX * (mw - 2 - vw) / std::max<int16_t>(1, maxPanX));
                    int16_t vy = my + 1 + (int16_t)((int32_t)s_panY * (mh - 2 - vh) / std::max<int16_t>(1, maxPanY));
                    gfx->drawRect(vx, vy, vw, vh, uiPrimary());
                }

                gfx->fillRect(0, SCREEN_H - 9, SCREEN_W, 9, COL_BLACK);
                gfx->setTextColor(COL_GRAY, COL_BLACK);
                gfx->setCursor(2, SCREEN_H - 8);
                if (mode == 0)      gfx->print("A:Mode B:Zoom+ C:Zoom-");
                else if (mode == 1) gfx->print("A:Mode B:Right C:Left");
                else                gfx->print("A:Mode B:Down  C:Up");
            }
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_LONG) {
            return;
        } else if (ev == BTN_A_LONG) {
            showHud = !showHud;
            halBeep(1500, 15);
            redraw = true;
        } else if (ev == BTN_A_SHORT) {
            mode = (maxPanX == 0 && maxPanY == 0) ? 0 : ((mode + 1) % 3);
            showHud = true;
            halBeep(1200, 12);
            redraw = true;
        } else if (ev == BTN_B_SHORT || ev == BTN_C_SHORT) {
            bool isPlus = (ev == BTN_B_SHORT);
            if (mode == 0) {
                int newZ = zIdx + (isPlus ? 1 : -1);
                if (newZ >= 0 && newZ < (int)levels.size()) {
                    float cx = (effW > 0) ? ((s_panX + SCREEN_W / 2.0f) / (float)effW) : 0.5f;
                    float cy = (effH > 0) ? ((s_panY + SCREEN_H / 2.0f) / (float)effH) : 0.5f;
                    zIdx = newZ;
                    uint16_t nextW = (rawW / levels[zIdx].jpgScale) * levels[zIdx].digZoom;
                    uint16_t nextH = (rawH / levels[zIdx].jpgScale) * levels[zIdx].digZoom;
                    s_panX = (int16_t)(cx * nextW - SCREEN_W / 2.0f);
                    s_panY = (int16_t)(cy * nextH - SCREEN_H / 2.0f);
                    halBeep(isPlus ? 1800 : 1000, 15);
                    redraw = true;
                }
            } else if (mode == 1) {
                int16_t nextX = s_panX + (isPlus ? 36 : -36);
                if (nextX < 0) nextX = 0;
                if (nextX > maxPanX) nextX = maxPanX;
                if (nextX != s_panX) { s_panX = nextX; redraw = true; }
            } else {
                int16_t nextY = s_panY + (isPlus ? 28 : -28);
                if (nextY < 0) nextY = 0;
                if (nextY > maxPanY) nextY = maxPanY;
                if (nextY != s_panY) { s_panY = nextY; redraw = true; }
            }
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}

// =============================================================================
// Context-Preserving Word-Wrap .TXT Reader
// - 4 roomy lines at 1x (14px pitch, 24 chars) or 3 lines at 2x (19px pitch)
// - Pressing Next Page carries the previous page's LAST line to the TOP line!
// - Hold Btn B scrolls 1 line at a time; exact line position saved in NVS
// =============================================================================
static std::vector<size_t> buildTextLines(const String& content, int cols) {
    std::vector<size_t> lines;
    size_t pos = 0;
    size_t len = content.length();

    while (pos < len) {
        lines.push_back(pos);
        size_t lineStart = pos;
        size_t lastSpace = (size_t)-1;
        int col = 0;

        while (pos < len && col < cols) {
            char c = content[pos];
            if (c == '\n') { pos++; break; }
            if (c == ' ') lastSpace = pos;
            pos++;
            col++;
        }

        if (col == cols && pos < len && content[pos] != '\n' && content[pos] != ' ' &&
            lastSpace != (size_t)-1 && lastSpace > lineStart) {
            pos = lastSpace + 1;
        } else {
            while (pos < len && content[pos] == ' ' && col == cols) pos++;
        }
    }
    if (lines.empty()) lines.push_back(0);
    return lines;
}

static void renderTextLinesWindow(const String& content, const std::vector<size_t>& lines,
                                  int topLine, uint8_t textSize, int cols, int rows) {
    uint16_t bgMain = uiBg();
    uint16_t txtCol = uiText();
    uint16_t prim   = uiPrimary();
    uint16_t sec    = uiSecondary();

    gfx->fillRect(0, BODY_Y, SCREEN_W, BODY_H, bgMain);
    gfx->setTextSize(textSize);

    int linePitch  = (textSize == 1) ? 14 : 19; // Spacious 6px vertical gap in 1x mode
    int yBase      = BODY_Y + 3;
    size_t len     = content.length();
    int totalLines = (int)lines.size();

    for (int r = 0; r < rows && (topLine + r) < totalLines; r++) {
        size_t lineStart = lines[topLine + r];
        size_t pos = lineStart;
        size_t lastSpace = (size_t)-1;
        int col = 0;

        while (pos < len && col < cols) {
            char c = content[pos];
            if (c == '\n') { pos++; break; }
            if (c == ' ') lastSpace = pos;
            pos++;
            col++;
        }

        size_t lineEnd = pos;
        if (col == cols && pos < len && content[pos] != '\n' && content[pos] != ' ' &&
            lastSpace != (size_t)-1 && lastSpace > lineStart) {
            lineEnd = lastSpace;
        }

        String line;
        for (size_t i = lineStart; i < lineEnd; i++) {
            char c = content[i];
            if (c != '\n') line += c;
        }

        int16_t yPos = yBase + r * linePitch;
        if (line.startsWith("---") || line.startsWith("===")) {
            gfx->drawFastHLine(4, yPos + 4, SCREEN_W - 12, sec);
        } else {
            bool isHeading = line.startsWith("Q:") || line.startsWith("#") || line.startsWith("Ch");
            gfx->setTextColor(isHeading ? prim : txtCol, bgMain);
            gfx->setCursor(4, yPos);
            gfx->print(line);
        }
    }

    // Right-edge scroll track & proportional thumb
    if (totalLines > rows) {
        int trackH = BODY_H - 6;
        int thumbH = std::max(6, (rows * trackH) / totalLines);
        int maxTop = totalLines - rows;
        int thumbY = BODY_Y + 3 + ((topLine * (trackH - thumbH)) / std::max(1, maxTop));
        gfx->drawFastVLine(SCREEN_W - 2, BODY_Y + 3, trackH, sec);
        gfx->fillRect(SCREEN_W - 3, thumbY, 2, thumbH, prim);
    }
}

static void openTextReader(const FileEntry& fe) {
    File f = LittleFS.open(fe.path, "r");
    if (!f) {
        uiDrawMessage("Error", "Cannot open file", fe.name.c_str(), COL_RED);
        delay(1000);
        return;
    }

    size_t maxRead = f.size();
    if (maxRead > 24576) maxRead = 24576;
    String raw;
    raw.reserve(maxRead + 1);
    while (f.available() && raw.length() < maxRead) {
        raw += (char)f.read();
    }
    f.close();

    String content = sanitizeText(raw);
    raw = "";

    uint8_t textSize = 1;
    int cols = 24;
    int rows = 4; // 4 roomy lines at 14px spacing; 1 line carries over per page
    auto lines = buildTextLines(content, cols);
    int totalLines = (int)lines.size();

    int topLine = (int)pageMemLoad(fe.path);
    if (topLine < 0 || topLine >= totalLines) topLine = 0;
    if (totalLines > rows && topLine > totalLines - rows) topLine = totalLines - rows;

    bool redraw = true;
    while (true) {
        totalLines = (int)lines.size();
        int step = std::max(1, rows - 1); // Carry previous page's last line to top of next page
        int totalPages = (totalLines <= rows) ? 1 : (1 + (totalLines - rows + step - 1) / step);
        int curPage = (topLine == 0) ? 1 : (1 + (topLine + step - 1) / step);
        if (curPage > totalPages) curPage = totalPages;

        if (redraw) {
            redraw = false;
            gfx->fillScreen(uiBg());
            uiDrawHeader(fe.name.c_str());
            renderTextLinesWindow(content, lines, topLine, textSize, cols, rows);
            char foot[32];
            snprintf(foot, sizeof(foot), "P%d/%d A:%ux B:Nx C:Pr", curPage, totalPages, textSize);
            uiDrawFooter(foot);
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) {
            // Advance by (rows - 1) lines so the bottom line remains visible at the top
            if (topLine + rows < totalLines) {
                topLine += step;
                if (topLine > totalLines - rows) topLine = totalLines - rows;
                pageMemSave(fe.path, (uint16_t)topLine);
                redraw = true;
            }
        } else if (ev == BTN_B_LONG) {
            // Single-line micro-scroll
            if (topLine + rows < totalLines) {
                topLine++;
                pageMemSave(fe.path, (uint16_t)topLine);
                redraw = true;
            }
        } else if (ev == BTN_C_SHORT) {
            // Go back by (rows - 1) lines preserving 1-line context overlap
            if (topLine > 0) {
                topLine -= step;
                if (topLine < 0) topLine = 0;
                pageMemSave(fe.path, (uint16_t)topLine);
                redraw = true;
            }
        } else if (ev == BTN_A_SHORT) {
            size_t curOffset = lines[topLine];
            textSize = (textSize == 1) ? 2 : 1;
            cols = (textSize == 1) ? 24 : 12;
            rows = (textSize == 1) ? 4 : 3;
            lines = buildTextLines(content, cols);
            totalLines = (int)lines.size();
            topLine = 0;
            for (int i = 0; i < totalLines; i++) {
                if (lines[i] <= curOffset) topLine = i;
                else break;
            }
            if (totalLines > rows && topLine > totalLines - rows) topLine = totalLines - rows;
            halBeep(1500, 15);
            redraw = true;
        } else if (ev == BTN_A_LONG) {
            bool nowPinned = pinsToggle(fe.path);
            halBeep(1800, 25);
            uiDrawFooter(nowPinned ? "Pinned to Formula Sheets!" : "Unpinned from Formulas");
            delay(650);
            redraw = true;
        } else if (ev == BTN_C_LONG) {
            pageMemSave(fe.path, (uint16_t)topLine);
            return;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}

static std::vector<FileEntry> loadAllFiles() {
    std::vector<FileEntry> out;
    auto scan = [&](const char* dirPath) {
        File dir = LittleFS.open(dirPath);
        if (!dir || !dir.isDirectory()) return;
        File f = dir.openNextFile();
        while (f) {
            if (!f.isDirectory()) {
                FileEntry fe;
                fe.path = String(f.path());
                if (!fe.path.startsWith("/")) fe.path = String(dirPath) + "/" + fe.path;
                fe.path.replace("//", "/");
                if (fe.path == "/routine.txt" || fe.path == "/rec.wav") {
                    f = dir.openNextFile();
                    continue;
                }
                int slash = fe.path.lastIndexOf('/');
                fe.name = (slash >= 0) ? fe.path.substring(slash + 1) : fe.path;
                fe.size = f.size();
                String low = fe.name;
                low.toLowerCase();
                fe.isImg = low.endsWith(".jpg") || low.endsWith(".jpeg");
                fe.isPinned = pinsIsPinned(fe.path);
                out.push_back(fe);
            }
            f = dir.openNextFile();
        }
    };
    scan("/");
    scan("/formulas");

    std::sort(out.begin(), out.end(), [](const FileEntry& a, const FileEntry& b) {
        if (a.isPinned != b.isPinned) return a.isPinned > b.isPinned;
        return a.name.compareTo(b.name) < 0;
    });
    return out;
}

static void showFileActionMenu(const FileEntry& fe) {
    const char* acts[4] = {
        "Open File",
        fe.isPinned ? "Unpin Formula Sheet" : "Pin as Formula Sheet",
        "Delete File",
        "Cancel"
    };
    int sel = 0;
    bool redraw = true;
    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            uint16_t prim   = uiPrimary();
            gfx->fillScreen(bgMain);
            uiDrawHeader(fe.name.c_str());
            for (int i = 0; i < 4; i++) {
                int y = BODY_Y + 4 + i * 13;
                bool act = (i == sel);
                uint16_t bg = act ? prim : bgMain;
                uint16_t fg = act ? uiContrastOn(bg) : (i == 2 ? COL_RED : uiText());
                gfx->fillRoundRect(4, y, SCREEN_W - 8, 11, 2, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(8, y + 2);
                gfx->print(acts[i]);
            }
            uiDrawFooter("A:Do  B:Dn  H-C:Back");
        }
        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) { sel = (sel + 1) % 4; redraw = true; }
        else if (ev == BTN_C_SHORT) { sel = (sel + 3) % 4; redraw = true; }
        else if (ev == BTN_C_LONG) return;
        else if (ev == BTN_A_SHORT) {
            if (sel == 0) {
                if (fe.isImg) openImageViewer(fe);
                else openTextReader(fe);
            } else if (sel == 1) {
                pinsToggle(fe.path);
                halBeep(1700, 25);
            } else if (sel == 2) {
                if (uiConfirmDialog("Delete File", fe.name.c_str())) {
                    LittleFS.remove(fe.path);
                    pinsRemove(fe.path);
                }
            }
            return;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}

void appFilesRun() {
    int sel = 0;
    int top = 0;
    bool reload = true;
    bool redraw = true;
    std::vector<FileEntry> list;

    while (true) {
        if (reload) {
            reload = false;
            list = loadAllFiles();
            if (sel >= (int)list.size()) sel = (list.size() > 0) ? (list.size() - 1) : 0;
            top = 0;
            redraw = true;
        }

        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            uint16_t prim   = uiPrimary();
            gfx->fillScreen(bgMain);
            uiDrawHeader("Files & Formulas");

            if (list.empty()) {
                gfx->setTextSize(1);
                gfx->setTextColor(COL_GRAY, bgMain);
                gfx->setCursor(10, 26);
                gfx->print("No study files yet!");
                gfx->setCursor(10, 40);
                gfx->print("Open OTA to upload");
                gfx->setCursor(10, 50);
                gfx->print("notes, PDFs or images.");
                uiDrawFooter("C: Back to Menu");
            } else {
                const int VISIBLE = 5;
                if (sel < top) top = sel;
                if (sel >= top + VISIBLE) top = sel - VISIBLE + 1;

                for (int i = 0; i < VISIBLE && (top + i) < (int)list.size(); i++) {
                    int idx = top + i;
                    const auto& fe = list[idx];
                    int y = BODY_Y + 2 + i * 11;
                    bool act = (idx == sel);
                    uint16_t bg = act ? prim : bgMain;
                    uint16_t fg = act ? uiContrastOn(bg) : (fe.isPinned ? COL_YELLOW : uiText());

                    gfx->fillRect(2, y, SCREEN_W - 4, 10, bg);
                    gfx->setTextColor(fg, bg);
                    gfx->setCursor(4, y + 1);
                    if (fe.isPinned) gfx->print("*");
                    gfx->print(fe.isImg ? "[I]" : "[T]");
                    String nm = fe.name;
                    int maxLen = fe.isPinned ? 15 : 16;
                    if ((int)nm.length() > maxLen) nm = nm.substring(0, maxLen);
                    gfx->print(nm);

                    gfx->setCursor(SCREEN_W - 28, y + 1);
                    if (fe.size >= 1024) gfx->printf("%uK", (unsigned)(fe.size / 1024));
                    else gfx->printf("%uB", (unsigned)fe.size);
                }
                uiDrawFooter("A:Open H-A:Opt H-C:Ex");
            }
        }

        BtnEvent ev = halPollButtons();
        if (list.empty()) {
            if (ev == BTN_C_SHORT || ev == BTN_C_LONG || ev == BTN_A_SHORT) return;
        } else {
            if (ev == BTN_B_SHORT) {
                sel = (sel + 1) % list.size();
                redraw = true;
            } else if (ev == BTN_C_SHORT) {
                sel = (sel + list.size() - 1) % list.size();
                redraw = true;
            } else if (ev == BTN_C_LONG) {
                return;
            } else if (ev == BTN_A_SHORT) {
                halBeep(1400, 15);
                if (list[sel].isImg) openImageViewer(list[sel]);
                else openTextReader(list[sel]);
                reload = true;
            } else if (ev == BTN_A_LONG) {
                showFileActionMenu(list[sel]);
                reload = true;
            }
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}
