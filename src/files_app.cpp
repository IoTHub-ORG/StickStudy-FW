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
// Software-Clipped Pan & Scroll JPEG Renderer (handles 160x82 AND 320x160/480x240)
// =============================================================================
static int16_t s_panX = 0;
static int16_t s_panY = 0;

static bool jpgPanCallback(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
    int16_t sx = x - s_panX;
    int16_t sy = y - s_panY;

    // Completely outside viewport?
    if (sx + (int16_t)w <= 0 || sx >= SCREEN_W || sy >= SCREEN_H) {
        return (sy < SCREEN_H);
    }
    if (sy + (int16_t)h <= 0) {
        return true;
    }

    // Fast path: entire MCU block fits inside screen
    if (sx >= 0 && sy >= 0 && sx + (int16_t)w <= SCREEN_W && sy + (int16_t)h <= SCREEN_H) {
        gfx->draw16bitRGBBitmap(sx, sy, bitmap, w, h);
        return true;
    }

    // Clipped path: copy visible sub-rectangle to stack buffer (MCU <= 16x16 = 256 px)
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
        // Fallback row-by-row for oversized blocks
        for (int16_t row = 0; row < vh; row++) {
            gfx->draw16bitRGBBitmap(sx + x0, sy + y0 + row, &bitmap[(y0 + row) * w + x0], vw, 1);
        }
    }
    return true;
}

static void openImageViewer(const FileEntry& fe) {
    TJpgDec.setSwapBytes(false); // Arduino_GFX takes native RGB565
    TJpgDec.setCallback(jpgPanCallback);

    uint16_t rawW = 0, rawH = 0;
    if (TJpgDec.getFsJpgSize(&rawW, &rawH, fe.path.c_str(), LittleFS) != JDR_OK || rawW == 0) {
        uiDrawMessage("Image Error", "Not a baseline JPG!", "Re-upload via OTA", COL_RED);
        delay(1500);
        return;
    }

    uint8_t scale = 1; // 1 = 1:1 full detail, 2 = 1:2 zoomed out overview
    s_panX = 0;
    s_panY = 0;
    bool panVertical = false; // false = Pan X, true = Pan Y
    bool showHud = true;
    bool redraw = true;

    while (true) {
        uint16_t effW = rawW / scale;
        uint16_t effH = rawH / scale;
        int16_t maxPanX = (effW > SCREEN_W) ? (effW - SCREEN_W) : 0;
        int16_t maxPanY = (effH > SCREEN_H) ? (effH - SCREEN_H) : 0;
        if (s_panX < 0) s_panX = 0;
        if (s_panY < 0) s_panY = 0;
        if (s_panX > maxPanX) s_panX = maxPanX;
        if (s_panY > maxPanY) s_panY = maxPanY;

        if (redraw) {
            redraw = false;
            gfx->fillScreen(COL_BLACK);
            TJpgDec.setJpgScale(scale);

            // If smaller than screen, center it
            int16_t drawPanX = s_panX;
            int16_t drawPanY = s_panY;
            if (effW < SCREEN_W) drawPanX = -((SCREEN_W - (int16_t)effW) / 2);
            if (effH < SCREEN_H) drawPanY = -((SCREEN_H - (int16_t)effH) / 2);
            int16_t savedX = s_panX, savedY = s_panY;
            s_panX = drawPanX;
            s_panY = drawPanY;
            TJpgDec.drawFsJpg(0, 0, fe.path.c_str(), LittleFS);
            s_panX = savedX;
            s_panY = savedY;

            if (showHud && (maxPanX > 0 || maxPanY > 0)) {
                gfx->fillRect(0, 0, 74, 10, COL_BLACK);
                gfx->setTextSize(1);
                gfx->setTextColor(themeAccent(), COL_BLACK);
                gfx->setCursor(2, 1);
                gfx->printf("%s 1:%u", panVertical ? "PAN-Y" : "PAN-X", scale);
            }
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_LONG) {
            return;
        } else if (ev == BTN_A_SHORT) {
            if (maxPanX > 0 || maxPanY > 0) {
                panVertical = !panVertical;
                showHud = true;
            } else {
                showHud = !showHud;
            }
            redraw = true;
        } else if (ev == BTN_A_LONG) {
            // Toggle 1:1 detail vs 1:2 overview zoom for wide diagrams
            if (rawW > SCREEN_W || rawH > SCREEN_H) {
                scale = (scale == 1) ? 2 : 1;
                s_panX = 0;
                s_panY = 0;
                halBeep(1600, 20);
                redraw = true;
            }
        } else if (ev == BTN_B_SHORT) {
            if (panVertical && s_panY < maxPanY) { s_panY += 28; redraw = true; }
            else if (!panVertical && s_panX < maxPanX) { s_panX += 36; redraw = true; }
        } else if (ev == BTN_C_SHORT) {
            if (maxPanX == 0 && maxPanY == 0) return;
            if (panVertical && s_panY > 0) { s_panY -= 28; redraw = true; }
            else if (!panVertical && s_panX > 0) { s_panX -= 36; redraw = true; }
            }

        halCheckIdleAndSleep();
        delay(12);
    }
}

// =============================================================================
// Word-Wrap .TXT Reader with Per-File Page Memory (NVS)
// =============================================================================
static const int TXT_COLS = 25;
static const int TXT_ROWS = 7;

static std::vector<size_t> buildPageIndex(const String& content) {
    std::vector<size_t> starts;
    starts.push_back(0);

    size_t pos = 0;
    size_t len = content.length();
    int row = 0;

    while (pos < len) {
        // Determine how many characters fit on this line using word-wrap
        size_t lineStart = pos;
        size_t lastSpace = (size_t)-1;
        int col = 0;

        while (pos < len && col < TXT_COLS) {
            char c = content[pos];
            if (c == '\r') { pos++; continue; }
            if (c == '\n') { pos++; break; }
            if (c == ' ') lastSpace = pos;
            pos++;
            col++;
        }

        // If we hit line limit mid-word, wrap back to lastSpace
        if (col == TXT_COLS && pos < len && content[pos] != '\n' && content[pos] != ' ' && lastSpace != (size_t)-1 && lastSpace > lineStart) {
            pos = lastSpace + 1;
        } else {
            while (pos < len && content[pos] == ' ' && col == TXT_COLS) pos++;
        }

        row++;
        if (row >= TXT_ROWS && pos < len) {
            starts.push_back(pos);
            row = 0;
        }
    }
    return starts;
}

static void renderTextPage(const String& content, size_t startOffset) {
    gfx->fillRect(0, BODY_Y, SCREEN_W, BODY_H, COL_BLACK);
    gfx->setTextSize(1);
    gfx->setTextColor(COL_WHITE, COL_BLACK);

    size_t pos = startOffset;
    size_t len = content.length();

    for (int row = 0; row < TXT_ROWS && pos < len; row++) {
        size_t lineStart = pos;
        size_t lastSpace = (size_t)-1;
        int col = 0;

        while (pos < len && col < TXT_COLS) {
            char c = content[pos];
            if (c == '\r') { pos++; continue; }
            if (c == '\n') { pos++; break; }
            if (c == ' ') lastSpace = pos;
            pos++;
            col++;
        }

         size_t lineEnd = pos;
        if (col == TXT_COLS && pos < len && content[pos] != '\n' && content[pos] != ' ' && lastSpace != (size_t)-1 && lastSpace > lineStart) {
            lineEnd = lastSpace;
            pos = lastSpace + 1;
        } else {
            while (pos < len && content[pos] == ' ' && col == TXT_COLS) pos++;
        }

        String line;
        
        for (size_t i = lineStart; i < lineEnd; i++) {
            char c = content[i];
            if (c != '\r' && c != '\n') line += c;
        }
        gfx->setCursor(3, BODY_Y + 2 + row * 8);
        gfx->print(line);
    }
}

static void openTextReader(const FileEntry& fe) {
    File f = LittleFS.open(fe.path, "r");
    if (!f) {
        uiDrawMessage("Error", "Cannot open file", fe.name.c_str(), COL_RED);
        delay(1000);
        return;
    }

    // Cap single read to 24KB to keep plenty of free heap
    size_t maxRead = f.size();
    if (maxRead > 24576) maxRead = 24576;
    String content;
    content.reserve(maxRead + 1);
    while (f.available() && content.length() < maxRead) {
        content += (char)f.read();
    }
    f.close();

    auto pages = buildPageIndex(content);
    uint16_t totalPages = pages.size();
    if (totalPages == 0) totalPages = 1;

    // Restore last-read page from NVS!
    uint16_t curPage = pageMemLoad(fe.path);
    if (curPage >= totalPages) curPage = 0;

    bool redraw = true;
    while (true) {
        if (redraw) {
            redraw = false;
            gfx->fillScreen(COL_BLACK);
            uiDrawHeader(fe.name.c_str());
            renderTextPage(content, pages[curPage]);
            char foot[32];
            snprintf(foot, sizeof(foot), "P%u/%u  B:Nx C:Pr H-C:Ex", curPage + 1, totalPages);
            uiDrawFooter(foot);
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) {
            if (curPage + 1 < totalPages) {
                curPage++;
                pageMemSave(fe.path, curPage);
                redraw = true;
            }
        } else if (ev == BTN_C_SHORT) {
            if (curPage > 0) {
                curPage--;
                pageMemSave(fe.path, curPage);
                redraw = true;
            }
        } else if (ev == BTN_A_SHORT) {
            // Quick jump: toggle back to Page 1 or last page
            curPage = (curPage == 0 && totalPages > 1) ? (totalPages - 1) : 0;
            pageMemSave(fe.path, curPage);
            halBeep(1500, 15);
            redraw = true;
        } else if (ev == BTN_A_LONG) {
            bool nowPinned = pinsToggle(fe.path);
            halBeep(1800, 25);
            uiDrawFooter(nowPinned ? "Pinned to Formula Sheets!" : "Unpinned from Formulas");
            delay(650);
            redraw = true;
        } else if (ev == BTN_C_LONG) {
            pageMemSave(fe.path, curPage);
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

    // Sort: Pinned Formula Sheets at the top, then alphabetical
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
            gfx->fillScreen(COL_BLACK);
            uiDrawHeader(fe.name.c_str());
            for (int i = 0; i < 4; i++) {
                int y = BODY_Y + 4 + i * 13;
                bool act = (i == sel);
                uint16_t bg = act ? themeAccent() : COL_BLACK;
                uint16_t fg = act ? COL_BLACK : (i == 2 ? COL_RED : COL_WHITE);
                gfx->fillRoundRect(4, y, SCREEN_W - 8, 11, 2, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(8, y + 2);
                gfx->print(acts[i]);
            }
            uiDrawFooter("A:Do  B:Dn  C:Back");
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
            gfx->fillScreen(COL_BLACK);
            uiDrawHeader("Files & Formulas");

            if (list.empty()) {
                gfx->setTextSize(1);
                gfx->setTextColor(COL_GRAY, COL_BLACK);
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
                    uint16_t bg = act ? themeAccent() : COL_BLACK;
                    uint16_t fg = act ? COL_BLACK : (fe.isPinned ? COL_YELLOW : COL_WHITE);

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
