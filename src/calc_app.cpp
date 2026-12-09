#include "calc_app.h"
#include "hal.h"
#include "ui.h"
#include <math.h>

// Recursive-descent expression evaluator:
// Supports +, -, *, /, ^ (right-assoc), r (sqrt prefix), unary -, parentheses ()
class ExprParser {
public:
        bool eval(const String& expr, double& outVal, String& err) {
        s = expr;
        int bal = 0;
        for (size_t i = 0; i < s.length(); i++) {
            if (s[i] == '(') bal++;
            else if (s[i] == ')' && bal > 0) bal--;
        }
        while (bal-- > 0) s += ')';
        pos = 0;
        hasErr = false;
        
        errMsg = "";
        double v = parseAddSub();
        skipSpaces();
        if (!hasErr && pos < (int)s.length()) {
            setErr("Syntax Err");
        }
        if (hasErr || isnan(v) || isinf(v)) {
            err = hasErr ? errMsg : "Math Err";
            return false;
        }
        outVal = v;
        return true;
    }

private:
    String s;
    int pos = 0;
    bool hasErr = false;
    String errMsg;

    void setErr(const char* m) {
        if (!hasErr) { hasErr = true; errMsg = m; }
    }

    void skipSpaces() {
        while (pos < (int)s.length() && s[pos] == ' ') pos++;
    }

    double parseAddSub() {
        double v = parseMulDiv();
        while (!hasErr) {
            skipSpaces();
            if (pos >= (int)s.length()) break;
            char c = s[pos];
            if (c == '+') { pos++; v += parseMulDiv(); }
            else if (c == '-') { pos++; v -= parseMulDiv(); }
            else break;
        }
        return v;
    }

    double parseMulDiv() {
        double v = parsePower();
        while (!hasErr) {
            skipSpaces();
            if (pos >= (int)s.length()) break;
            char c = s[pos];
            if (c == '*') { pos++; v *= parsePower(); }
            else if (c == '/') {
                pos++;
                double d = parsePower();
                if (fabs(d) < 1e-12) { setErr("Div by 0"); return 0; }
                v /= d;
            } else break;
        }
        return v;
    }

    double parsePower() {
        double base = parseUnary();
        skipSpaces();
        if (!hasErr && pos < (int)s.length() && s[pos] == '^') {
            pos++;
            double expVal = parsePower(); // right-associative
            return pow(base, expVal);
        }
        return base;
    }

    double parseUnary() {
        skipSpaces();
        if (pos >= (int)s.length()) { setErr("Syntax Err"); return 0; }
        if (s[pos] == '+') { pos++; return parseUnary(); }
        if (s[pos] == '-') { pos++; return -parseUnary(); }
        if (s[pos] == 'r') { // sqrt token
            pos++;
            double v = parseUnary();
            if (v < 0) { setErr("Neg Root"); return 0; }
            return sqrt(v);
        }
        return parsePrimary();
    }

    double parsePrimary() {
        skipSpaces();
        if (pos >= (int)s.length()) { setErr("Syntax Err"); return 0; }
        if (s[pos] == '(') {
            pos++;
            double v = parseAddSub();
            skipSpaces();
            if (pos < (int)s.length() && s[pos] == ')') pos++;
            else setErr("Missing )");
            return v;
        }
        int start = pos;
        bool dotSeen = false;
        while (pos < (int)s.length() && (isdigit(s[pos]) || (s[pos] == '.' && !dotSeen))) {
            if (s[pos] == '.') dotSeen = true;
            pos++;
        }
        if (pos == start) { setErr("Syntax Err"); return 0; }
        return s.substring(start, pos).toDouble();
    }
};

static String formatResult(double v) {
    if (fabs(v) < 1e-10) return "0";
    char buf[32];
    if (fabs(v) >= 1e9 || (fabs(v) > 0 && fabs(v) < 1e-5)) {
        snprintf(buf, sizeof(buf), "%.5g", v);
        return String(buf);
    }
    snprintf(buf, sizeof(buf), "%.6f", v);
    String str(buf);
    while (str.indexOf('.') >= 0 && str.endsWith("0")) str.remove(str.length() - 1);
    if (str.endsWith(".")) str.remove(str.length() - 1);
    return str;
}

void appCalcRun() {
    // 4 rows x 6 cols Bruce/Launcher-style cursor grid
    static const char* LABELS[24] = {
        "7", "8", "9", "/", "^", "C",
        "4", "5", "6", "*", "rt", "<",
        "1", "2", "3", "-", "(", ")",
        "0", ".", "+-", "+", "=", "EX"
    };

    String expr = "";
    String resultStr = "0";
    bool justEvaluated = false;
    int cursor = 0;
    bool redraw = true;
    ExprParser parser;

    while (true) {
        if (redraw) {
            redraw = false;
            gfx->fillScreen(COL_BLACK);

            // Display area (y: 0..23)
            gfx->fillRect(0, 0, SCREEN_W, 23, COL_CARD);
            gfx->drawFastHLine(0, 23, SCREEN_W, themeAccent());

            // Expression line (replace internal 'r' with "rt" for display)
            String dispExpr = expr;
            dispExpr.replace("r", "rt");
            if (dispExpr.length() > 25) dispExpr = dispExpr.substring(dispExpr.length() - 25);
            gfx->setTextSize(1);
            gfx->setTextColor(COL_GRAY, COL_CARD);
            gfx->setCursor(3, 2);
            gfx->print(dispExpr.length() ? dispExpr : "Calc (Hold A = Eval)");

            // Result line (right-aligned)
            String resShow = resultStr;
            if (resShow.length() > 24) resShow = resShow.substring(0, 24);
            gfx->setTextColor(themeAccent(), COL_CARD);
            int16_t rx = SCREEN_W - 4 - (resShow.length() * 6);
            if (rx < 3) rx = 3;
            gfx->setCursor(rx, 13);
            gfx->print(resShow);

            // 4x6 Button Grid (y: 25..81, cell: 26x13)
            for (int r = 0; r < 4; r++) {
                for (int c = 0; c < 6; c++) {
                    int idx = r * 6 + c;
                    int x = 2 + c * 26;
                    int y = 25 + r * 14;
                    bool sel = (cursor == idx);

                    uint16_t bg = sel ? themeAccent() : COL_DARKGRAY;
                    if (!sel && (idx == 22)) bg = themeAccentDim(); // '=' key highlight
                    if (!sel && (idx == 5 || idx == 23)) bg = 0x3800; // 'C' / 'EX'
                    uint16_t fg = sel ? COL_BLACK : COL_WHITE;

                    gfx->fillRoundRect(x, y, 24, 12, 2, bg);
                    gfx->setTextColor(fg, bg);
                    int tx = x + (24 - (int)strlen(LABELS[idx]) * 6) / 2;
                    gfx->setCursor(tx, y + 2);
                    gfx->print(LABELS[idx]);
                }
            }
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) {
            cursor = (cursor + 1) % 24;
            redraw = true;
        } else if (ev == BTN_B_LONG) {
            cursor = (cursor + 6) % 24; // Jump down one row
            redraw = true;
        } else if (ev == BTN_C_SHORT) {
            cursor = (cursor + 23) % 24;
            redraw = true;
        } else if (ev == BTN_C_LONG) {
            return;
        } else if (ev == BTN_A_LONG) {
            // Shortcut: Evaluate immediately
            if (expr.length() > 0) {
                double val = 0;
                String err;
                if (parser.eval(expr, val, err)) {
                    resultStr = formatResult(val);
                    justEvaluated = true;
                    halBeep(1800, 25);
                } else {
                    resultStr = err;
                    halBeep(400, 80);
                }
                redraw = true;
            }
        } else if (ev == BTN_A_SHORT) {
            halBeep(1300, 12);
            const char* key = LABELS[cursor];

            if (strcmp(key, "EX") == 0) {
                return;
            } else if (strcmp(key, "C") == 0) {
                expr = "";
                resultStr = "0";
                justEvaluated = false;
            } else if (strcmp(key, "<") == 0) {
                if (expr.length() > 0) expr.remove(expr.length() - 1);
                justEvaluated = false;
            } else if (strcmp(key, "=") == 0) {
                if (expr.length() > 0) {
                    double val = 0;
                    String err;
                    if (parser.eval(expr, val, err)) {
                        resultStr = formatResult(val);
                        justEvaluated = true;
                        halBeep(1800, 25);
                    } else {
                        resultStr = err;
                        halBeep(400, 80);
                    }
                }
        
               } else if (strcmp(key, "+-") == 0) {
                if (justEvaluated) {
                    expr = resultStr.startsWith("-") ? resultStr.substring(1) : ("-" + resultStr);
                    justEvaluated = false;
                } else {
                    if (expr.startsWith("-")) expr.remove(0, 1);
                    else expr = "-" + expr;
                }
            } else if (strcmp(key, "rt") == 0) {

                    
                if (justEvaluated) { expr = "r(" + resultStr + ")"; justEvaluated = false; }
                else expr += "r(";
            } else {
                bool isOp = (key[0] == '+' || key[0] == '-' || key[0] == '*' || key[0] == '/' || key[0] == '^');
                if (justEvaluated) {
                    expr = isOp ? (resultStr + String(key)) : String(key);
                    justEvaluated = false;
                } else {
                    if (expr.length() < 42) expr += key;
                }
            }
            redraw = true;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}
