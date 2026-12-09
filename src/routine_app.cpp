#include "routine_app.h"
#include "hal.h"
#include "ui.h"
#include <algorithm>

static const char* ROUTINE_PATH = "/routine.txt";

std::vector<RoutineTask> routineLoad() {
    std::vector<RoutineTask> list;
    if (!LittleFS.exists(ROUTINE_PATH)) return list;

    File f = LittleFS.open(ROUTINE_PATH, "r");
    if (!f) return list;

    while (f.available()) {
        String line = f.readStringUntil('\n');
        line.trim();
        if (line.length() == 0) continue;
        int p1 = line.indexOf('|');
        int p2 = (p1 >= 0) ? line.indexOf('|', p1 + 1) : -1;
        if (p1 < 0 || p2 < 0) continue;

        RoutineTask t;
        t.done = (line.substring(0, p1) == "1");
        t.timeStr = line.substring(p1 + 1, p2);
        t.desc = line.substring(p2 + 1);
        t.timeStr.trim();
        t.desc.trim();
        if (t.timeStr.length() > 5) t.timeStr = t.timeStr.substring(0, 5);
        if (t.desc.length() > 0) list.push_back(t);
    }
    f.close();

    std::sort(list.begin(), list.end(), [](const RoutineTask& a, const RoutineTask& b) {
        return a.timeStr.compareTo(b.timeStr) < 0;
    });
    return list;
}

void routineSave(const std::vector<RoutineTask>& tasks) {
    File f = LittleFS.open(ROUTINE_PATH, "w");
    if (!f) return;
    for (const auto& t : tasks) {
        String cleanDesc = t.desc;
        cleanDesc.replace("|", "/");
        cleanDesc.replace("\n", " ");
        cleanDesc.replace("\r", "");
        String cleanTime = t.timeStr;
        cleanTime.replace("|", ":");
        f.printf("%d|%s|%s\n", t.done ? 1 : 0, cleanTime.c_str(), cleanDesc.c_str());
    }
    f.close();
}

static bool addOrEditTask(RoutineTask& task, bool isEdit) {
    String tm = isEdit ? task.timeStr : "07:00";
    if (!uiKeyboardInput("Time", tm, false)) return false;
    tm.trim();
    if (tm.length() == 0) tm = "00:00";
    if (tm.length() > 5) tm = tm.substring(0, 5);

    String ds = isEdit ? task.desc : "";
    if (!uiKeyboardInput("Task", ds, false)) return false;
    ds.trim();
    if (ds.length() == 0) return false;

    task.timeStr = tm;
    task.desc = ds;
    if (!isEdit) task.done = false;
    return true;
}

static bool showRoutineMenu(std::vector<RoutineTask>& tasks, int& sel) {
    bool hasTasks = !tasks.empty();
    const char* opts[5] = {
        "Add New Task",
        "Edit Selected",
        "Delete Selected",
        "Reset All Ticks",
        "Cancel"
    };
    int count = hasTasks ? 5 : 2;
    int mSel = 0;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            gfx->fillScreen(uiBg());
            uiDrawHeader("Routine Menu");
            for (int i = 0; i < count; i++) {
                const char* label = hasTasks ? opts[i] : (i == 0 ? "Add New Task" : "Cancel");
                int y = BODY_Y + 2 + i * 11;
                bool act = (i == mSel);
                uint16_t bg = act ? uiPrimary() : uiBg();
                uint16_t fg = act ? uiContrastOn(uiPrimary()) : ((hasTasks && i == 2) ? COL_RED : uiText());
                gfx->fillRect(2, y, SCREEN_W - 4, 10, bg);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(6, y + 1);
                gfx->print(label);
            }
            uiDrawFooter("A:Do  B:Dn  H-C:Back");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) { mSel = (mSel + 1) % count; redraw = true; }
        else if (ev == BTN_C_SHORT) { mSel = (mSel + count - 1) % count; redraw = true; }
        else if (ev == BTN_C_LONG) return false;
        else if (ev == BTN_A_SHORT) {
            halBeep(1500, 18);
            if (!hasTasks) {
                if (mSel == 0) {
                    RoutineTask nt;
                    if (addOrEditTask(nt, false)) {
                        tasks.push_back(nt);
                        routineSave(tasks);
                        return true;
                    }
                }
                return false;
            }
            if (mSel == 0) {
                RoutineTask nt;
                if (addOrEditTask(nt, false)) {
                    tasks.push_back(nt);
                    routineSave(tasks);
                    return true;
                }
            } else if (mSel == 1) {
                if (addOrEditTask(tasks[sel], true)) {
                    routineSave(tasks);
                    return true;
                }
            } else if (mSel == 2) {
                if (uiConfirmDialog("Delete Task", tasks[sel].desc.substring(0, 22).c_str())) {
                    tasks.erase(tasks.begin() + sel);
                    routineSave(tasks);
                    if (sel >= (int)tasks.size() && sel > 0) sel--;
                    return true;
                }
            } else if (mSel == 3) {
                for (auto& t : tasks) t.done = false;
                routineSave(tasks);
                return true;
            }
            return false;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}

void appRoutineRun() {
    auto tasks = routineLoad();
    int sel = 0;
    int top = 0;
    bool redrawAll = true;
    int marqueePos = 0;
    uint32_t lastMarqueeMs = millis();
    uint32_t selChangedMs = millis();

    static const int DESC_CHARS = 17;
    static const int VISIBLE = 4;

    auto drawTaskRow = [&](int i, int idx, int mOffset) {
        const auto& t = tasks[idx];
        int y = BODY_Y + 3 + i * 14;
        bool act = (idx == sel);

        uint16_t rowBg = act ? uiPrimary() : uiCardBg();
        uint16_t rowFg = act ? uiContrastOn(rowBg) : (t.done ? COL_GRAY : uiText());

        gfx->fillRoundRect(3, y, SCREEN_W - 6, 12, 2, rowBg);

        // Checkbox [x] or [ ]
        gfx->drawRect(6, y + 2, 8, 8, act ? rowFg : (t.done ? COL_GREEN : uiPrimary()));
        if (t.done) {
            gfx->fillRect(8, y + 4, 4, 4, act ? rowFg : COL_GREEN);
        }

        // Time HH:MM
        gfx->setTextSize(1);
        gfx->setTextColor(act ? rowFg : uiPrimary(), rowBg);
        gfx->setCursor(17, y + 2);
        gfx->print(t.timeStr);

        // Description (continuous marquee if longer than 17 chars on selected row)
        String show;
        if ((int)t.desc.length() <= DESC_CHARS) {
            show = t.desc;
        } else if (act) {
            String loopStr = t.desc + "  *  ";
            int len = loopStr.length();
            int off = mOffset % len;
            for (int k = 0; k < DESC_CHARS; k++) {
                show += loopStr[(off + k) % len];
            }
        } else {
            show = t.desc.substring(0, DESC_CHARS - 2) + "..";
        }

        gfx->setTextColor(rowFg, rowBg);
        gfx->setCursor(52, y + 2);
        gfx->print(show);

        if (t.done) {
            int sw = min((int)show.length(), DESC_CHARS) * 6;
            gfx->drawFastHLine(52, y + 6, sw, rowFg);
        }
    };

    while (true) {
        if (redrawAll) {
            redrawAll = false;
            gfx->fillScreen(uiBg());

            int doneCnt = 0;
            for (const auto& t : tasks) if (t.done) doneCnt++;
            char hdr[20];
            snprintf(hdr, sizeof(hdr), "Routine %d/%d", doneCnt, (int)tasks.size());
            uiDrawHeader(hdr);

            if (tasks.empty()) {
                gfx->setTextSize(1);
                gfx->setTextColor(uiText(), uiBg());
                gfx->setCursor(14, 24);
                gfx->print("No tasks in routine!");
                gfx->setTextColor(COL_GRAY, uiBg());
                gfx->setCursor(14, 38);
                gfx->print("Press A: Add task");
                gfx->setCursor(14, 50);
                gfx->print("Or add via OTA WebUI");
                uiDrawFooter("A:Add  H-C:Menu");
            } else {
                if (sel < top) top = sel;
                if (sel >= top + VISIBLE) top = sel - VISIBLE + 1;
                for (int i = 0; i < VISIBLE && (top + i) < (int)tasks.size(); i++) {
                    drawTaskRow(i, top + i, marqueePos);
                }
                uiDrawFooter("A:Tick H-A:Add/Ed H-C:Ex");
            }
        }

        // Smooth continuous marquee for long selected task description
        if (!tasks.empty() && (int)tasks[sel].desc.length() > DESC_CHARS) {
            uint32_t now = millis();
            if ((now - selChangedMs) > 700 && (now - lastMarqueeMs) >= 190) {
                lastMarqueeMs = now;
                marqueePos++;
                drawTaskRow(sel - top, sel, marqueePos);
            }
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_LONG) {
            return;
        } else if (tasks.empty()) {
            if (ev == BTN_A_SHORT || ev == BTN_A_LONG) {
                RoutineTask nt;
                if (addOrEditTask(nt, false)) {
                    tasks.push_back(nt);
                    routineSave(tasks);
                    tasks = routineLoad();
                }
                redrawAll = true;
            } else if (ev == BTN_C_SHORT) {
                return;
            }
        } else {
            if (ev == BTN_B_SHORT) {
                sel = (sel + 1) % (int)tasks.size();
                marqueePos = 0;
                selChangedMs = millis();
                redrawAll = true;
            } else if (ev == BTN_C_SHORT) {
                sel = (sel + (int)tasks.size() - 1) % (int)tasks.size();
                marqueePos = 0;
                selChangedMs = millis();
                redrawAll = true;
            } else if (ev == BTN_A_SHORT) {
                tasks[sel].done = !tasks[sel].done;
                routineSave(tasks);
                halBeep(tasks[sel].done ? 2000 : 1000, 22);
                redrawAll = true;
            } else if (ev == BTN_A_LONG) {
                if (showRoutineMenu(tasks, sel)) {
                    tasks = routineLoad();
                    if (sel >= (int)tasks.size() && !tasks.empty()) sel = tasks.size() - 1;
                }
                marqueePos = 0;
                selChangedMs = millis();
                redrawAll = true;
            }
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}

