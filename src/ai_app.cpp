#include "ai_app.h"
#include "hal.h"
#include "ui.h"
#include "wifi_ota.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <driver/i2s.h>

#define MIC_RATE      16000
#define REC_PATH      "/rec.wav"
#define MAX_REC_MS    8000

// =============================================================================
// UTF-8 Sanitizer for crisp 7-bit ASCII display on ST7735S
// =============================================================================
static String sanitizeAiText(const String& raw) {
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
// JSON Helpers (extract string field & escape prompt safely)
// =============================================================================
static String jsonEscapeStr(const String& s) {
    String out;
    out.reserve(s.length() + 8);
    for (size_t i = 0; i < s.length(); i++) {
        char c = s[i];
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') {}
        else if (c == '\t') out += " ";
        else out += c;
    }
    return out;
}

static String extractJsonField(const String& json, const char* key) {
    String pat = String("\"") + key + "\"";
    int kPos = json.indexOf(pat);
    if (kPos < 0) return "";
    int colon = json.indexOf(':', kPos + pat.length());
    if (colon < 0) return "";
    int qStart = json.indexOf('"', colon + 1);
    if (qStart < 0) return "";

    String out;
    size_t i = qStart + 1;
    while (i < json.length()) {
        char c = json[i];
        if (c == '\\' && i + 1 < json.length()) {
            char nxt = json[i + 1];
            if (nxt == '"' || nxt == '\\' || nxt == '/') { out += nxt; i += 2; }
            else if (nxt == 'n' || nxt == 'r') { out += '\n'; i += 2; }
            else if (nxt == 't') { out += ' '; i += 2; }
            else if (nxt == 'u' && i + 5 < json.length()) {
                String hex = json.substring(i + 2, i + 6);
                uint16_t cp = (uint16_t)strtol(hex.c_str(), nullptr, 16);
                if (cp >= 32 && cp <= 126) out += (char)cp;
                else if (cp == 0x00B0) out += "deg";
                else if (cp == 0x00B2) out += "^2";
                else if (cp == 0x00D7) out += "*";
                else if (cp == 0x2212 || cp == 0x2013) out += "-";
                i += 6;
            } else {
                i += 2;
            }
        } else if (c == '"') {
            break;
        } else {
            out += c;
            i++;
        }
    }
    return out;
}

// =============================================================================
// Shared Configurable PDM I2S Driver Init & Warmup
// Uses Settings -> Microphone parameters (pins, gain, channel slot, DSR, gate)
// =============================================================================
static bool micDriverStart(int& outActiveSlot, int32_t& outDcOffset) {
    i2s_config_t i2s_cfg = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX | I2S_MODE_PDM),
        .sample_rate = MIC_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 6,
        .dma_buf_len = 256,
        .use_apll = false,
        .tx_desc_auto_clear = false,
        .fixed_mclk = 0
    };

    i2s_pin_config_t pin_cfg = {
        .mck_io_num = I2S_PIN_NO_CHANGE,
        .bck_io_num = I2S_PIN_NO_CHANGE,
        .ws_io_num = (int)cfg.micClkPin,
        .data_out_num = I2S_PIN_NO_CHANGE,
        .data_in_num = (int)cfg.micDataPin
    };

    if (i2s_driver_install(I2S_NUM_0, &i2s_cfg, 0, nullptr) != ESP_OK) {
        return false;
    }
    if (i2s_set_pin(I2S_NUM_0, &pin_cfg) != ESP_OK) {
        i2s_driver_uninstall(I2S_NUM_0);
        return false;
    }
    i2s_set_pdm_rx_down_sample(I2S_NUM_0, cfg.micDsr16 ? I2S_PDM_DSR_16S : I2S_PDM_DSR_8S);

    // Warm up PDM mic (~200 ms) and auto-lock onto active slot if set to Auto
    int16_t stereoBuf[512];
    size_t bytesRead = 0;
    uint64_t energy0 = 0, energy1 = 0;
    int32_t prev0 = 0, prev1 = 0;

    for (int k = 0; k < 12; k++) {
        if (i2s_read(I2S_NUM_0, stereoBuf, sizeof(stereoBuf), &bytesRead, 50) == ESP_OK && bytesRead > 0) {
            int frames = bytesRead / 4;
            if (k >= 6) {
                for (int i = 0; i < frames; i++) {
                    int32_t s0 = stereoBuf[i * 2];
                    int32_t s1 = stereoBuf[i * 2 + 1];
                    energy0 += (uint32_t)abs(s0 - prev0);
                    energy1 += (uint32_t)abs(s1 - prev1);
                    prev0 = s0;
                    prev1 = s1;
                }
            }
        }
    }

    if (cfg.micChannel == 1)      outActiveSlot = 0;
    else if (cfg.micChannel == 2) outActiveSlot = 1;
    else                          outActiveSlot = (energy1 > energy0) ? 1 : 0;

    outDcOffset = (outActiveSlot == 0) ? prev0 : prev1;
    return true;
}

// =============================================================================
// Live Microphone VU Meter Test (callable directly from Settings -> Microphone)
// =============================================================================
void appAiMicTest() {
    g_sleepInhibit = true;
    int activeSlot = 0;
    int32_t dcOffset = 0;

    if (!micDriverStart(activeSlot, dcOffset)) {
        uiDrawMessage("Mic Test", "I2S init failed!", "Check CLK/DATA pins", COL_RED);
        delay(1400);
        g_sleepInhibit = false;
        return;
    }

    uint16_t bgMain = uiBg();
    uint16_t prim = uiPrimary();
    gfx->fillScreen(bgMain);
    uiDrawHeader("Live Mic Test");
    gfx->setTextSize(1);
    gfx->setTextColor(uiText(), bgMain);
    gfx->setCursor(6, 16);
    gfx->printf("CLK:%u DAT:%u G:%ux %s",
        cfg.micClkPin, cfg.micDataPin, cfg.micGain, cfg.micDsr16 ? "16S" : "8S");
    gfx->drawRect(6, 30, 148, 12, uiSecondary());
    uiDrawFooter("Speak now!  C:Exit");

    int16_t stereoBuf[512];
    size_t bytesRead = 0;
    uint32_t maxSeen = 0;

    while (true) {
        if (i2s_read(I2S_NUM_0, stereoBuf, sizeof(stereoBuf), &bytesRead, 40) == ESP_OK && bytesRead > 0) {
            int frames = bytesRead / 4;
            uint32_t peak = 0;
            int32_t gain = (cfg.micGain < 1) ? 1 : cfg.micGain;

            for (int i = 0; i < frames; i++) {
                int32_t raw = stereoBuf[i * 2 + activeSlot];
                dcOffset = (dcOffset * 63 + raw) >> 6;
                int32_t val = (raw - dcOffset) * gain;
                if (val > 32767) val = 32767;
                if (val < -32768) val = -32768;
                uint32_t av = (val < 0) ? -val : val;
                if (av > peak) peak = av;
            }
            if (peak > maxSeen) maxSeen = peak;

            int barW = (int)((peak * 144) / 30000);
            if (barW > 144) barW = 144;
            uint16_t barCol = (peak > 28000) ? COL_RED : (peak >= cfg.micMinPeak ? COL_GREEN : prim);
            gfx->fillRect(8, 32, barW, 8, barCol);
            gfx->fillRect(8 + barW, 32, 144 - barW, 8, bgMain);

            gfx->setTextColor(COL_GRAY, bgMain);
            gfx->setCursor(6, 48);
            gfx->printf("Slot:%d Peak:%5lu     ", activeSlot, (unsigned long)peak);
            gfx->setCursor(6, 59);
            gfx->printf("Max:%5lu Gate:%u    ", (unsigned long)maxSeen, cfg.micMinPeak);
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_SHORT || ev == BTN_C_LONG || ev == BTN_A_SHORT) {
            break;
        }
        delay(5);
    }

    i2s_driver_uninstall(I2S_NUM_0);
    g_sleepInhibit = false;
    halResetIdleTimer();
}

// =============================================================================
// Voice Recorder -> LittleFS (/rec.wav)
// =============================================================================
static void writeWavHeader(File& f, uint32_t dataBytes) {
    uint32_t fileSize = dataBytes + 36;
    uint32_t byteRate = MIC_RATE * 2;
    uint16_t blockAlign = 2;
    uint16_t bitsPerSample = 16;
    uint16_t numChannels = 1;
    uint16_t audioFormat = 1;
    uint32_t sampleRate = MIC_RATE;
    uint32_t subchunk1Size = 16;

    f.seek(0);
    f.write((const uint8_t*)"RIFF", 4);
    f.write((const uint8_t*)&fileSize, 4);
    f.write((const uint8_t*)"WAVE", 4);
    f.write((const uint8_t*)"fmt ", 4);
    f.write((const uint8_t*)&subchunk1Size, 4);
    f.write((const uint8_t*)&audioFormat, 2);
    f.write((const uint8_t*)&numChannels, 2);
    f.write((const uint8_t*)&sampleRate, 4);
    f.write((const uint8_t*)&byteRate, 4);
    f.write((const uint8_t*)&blockAlign, 2);
    f.write((const uint8_t*)&bitsPerSample, 2);
    f.write((const uint8_t*)"data", 4);
    f.write((const uint8_t*)&dataBytes, 4);
}

static bool recordVoiceToWav(uint32_t& outDurationMs, String& outReason) {
    outDurationMs = 0;
    outReason = "";
    if (LittleFS.exists(REC_PATH)) LittleFS.remove(REC_PATH);

    File wav = LittleFS.open(REC_PATH, "w");
    if (!wav) { outReason = "FS write failed"; return false; }
    uint8_t blankHdr[44] = {0};
    wav.write(blankHdr, 44);

    int activeSlot = 0;
    int32_t dcOffset = 0;
    if (!micDriverStart(activeSlot, dcOffset)) {
        wav.close();
        LittleFS.remove(REC_PATH);
        outReason = "I2S pin error";
        return false;
    }

    uint16_t bgMain = uiBg();
    uint16_t prim = uiPrimary();
    gfx->fillScreen(bgMain);
    uiDrawHeader("Listening...");
    gfx->setTextSize(1);
    gfx->setTextColor(COL_RED, bgMain);
    gfx->setCursor(26, 18);
    gfx->print("* RECORDING VOICE");
    gfx->setTextColor(COL_GRAY, bgMain);
    gfx->setCursor(16, 30);
    gfx->print("Release Btn A to send");
    gfx->drawRect(14, 46, 132, 10, uiSecondary());

    int16_t stereoBuf[512];
    int16_t monoBuf[256];
    size_t bytesRead = 0;
    int32_t gain = (cfg.micGain < 1) ? 1 : cfg.micGain;
    uint32_t totalDataBytes = 0;
    uint32_t maxOverallPeak = 0;
    uint32_t startMs = millis();

    while (digitalRead(PIN_BTN_A) == LOW && (millis() - startMs) < MAX_REC_MS) {
        if (i2s_read(I2S_NUM_0, stereoBuf, sizeof(stereoBuf), &bytesRead, 50) == ESP_OK && bytesRead > 0) {
            int frames = bytesRead / 4;
            uint32_t peak = 0;

            for (int i = 0; i < frames; i++) {
                int32_t raw = stereoBuf[i * 2 + activeSlot];
                dcOffset = (dcOffset * 63 + raw) >> 6;
                int32_t val = (raw - dcOffset) * gain;
                if (val > 32767) val = 32767;
                if (val < -32768) val = -32768;
                monoBuf[i] = (int16_t)val;
                uint32_t av = (val < 0) ? -val : val;
                if (av > peak) peak = av;
            }
            if (peak > maxOverallPeak) maxOverallPeak = peak;

            wav.write((const uint8_t*)monoBuf, frames * 2);
            totalDataBytes += frames * 2;

            int barW = (int)((peak * 128) / 28000);
            if (barW > 128) barW = 128;
            uint16_t barCol = (peak > 28000) ? COL_RED : prim;
            gfx->fillRect(16, 48, barW, 6, barCol);
            gfx->fillRect(16 + barW, 48, 128 - barW, 6, bgMain);

            gfx->setTextColor(COL_GRAY, bgMain);
            gfx->setCursor(14, 61);
            gfx->printf("S%d G%ux Pk:%5lu  ", activeSlot, cfg.micGain, (unsigned long)peak);
        }
    }

    outDurationMs = millis() - startMs;
    i2s_driver_uninstall(I2S_NUM_0); // Free I2S DMA buffers before TLS

    if (totalDataBytes < 6400) {
        wav.close();
        LittleFS.remove(REC_PATH);
        outReason = "Hold Btn A longer";
        return false;
    }
    if (cfg.micMinPeak > 0 && maxOverallPeak < cfg.micMinPeak) {
        wav.close();
        LittleFS.remove(REC_PATH);
        outReason = "Too quiet (Pk:" + String(maxOverallPeak) + ")";
        return false;
    }

    writeWavHeader(wav, totalDataBytes);
    wav.close();
    return true;
}

// =============================================================================
// HTTPS Client Helper (Content-Length & Chunked transfer encoding)
// =============================================================================
static String readHttpBody(WiFiClientSecure& client, int& outCode) {
    outCode = 0;
    uint32_t t0 = millis();
    while (!client.available() && client.connected() && (millis() - t0) < 15000) {
        delay(15);
    }
    if (!client.available()) return "";

    String statusLine = client.readStringUntil('\n');
    int sp1 = statusLine.indexOf(' ');
    if (sp1 > 0) outCode = statusLine.substring(sp1 + 1).toInt();

    bool isChunked = false;
    while (client.connected() || client.available()) {
        String h = client.readStringUntil('\n');
        h.trim();
        if (h.length() == 0) break;
        String low = h;
        low.toLowerCase();
        if (low.startsWith("transfer-encoding:") && low.indexOf("chunked") >= 0) {
            isChunked = true;
        }
    }

    String body;
    body.reserve(2048);

    if (isChunked) {
        while (client.connected() || client.available()) {
            String szLine = client.readStringUntil('\n');
            szLine.trim();
            if (szLine.length() == 0) continue;
            int semi = szLine.indexOf(';');
            if (semi >= 0) szLine = szLine.substring(0, semi);
            long chunkLen = strtol(szLine.c_str(), nullptr, 16);
            if (chunkLen <= 0) break;

            long rem = chunkLen;
            uint8_t buf[256];
            while (rem > 0) {
                uint32_t wt = millis();
                while (!client.available() && client.connected() && (millis() - wt) < 5000) delay(5);
                if (!client.available()) break;
                int toRead = (rem > (long)sizeof(buf)) ? sizeof(buf) : (int)rem;
                int got = client.read(buf, toRead);
                if (got <= 0) break;
                if (body.length() < 12000) {
                    for (int k = 0; k < got; k++) body += (char)buf[k];
                }
                rem -= got;
            }
            client.readStringUntil('\n');
        }
    } else {
        uint32_t wt = millis();
        while ((client.connected() || client.available()) && (millis() - wt) < 8000) {
            while (client.available()) {
                wt = millis();
                char c = (char)client.read();
                if (body.length() < 12000) body += c;
            }
            delay(5);
        }
    }
    return body;
}

// =============================================================================
// Step 1: Stream /rec.wav -> Groq Whisper STT (whisper-large-v3-turbo)
// =============================================================================
static bool groqTranscribeWav(String& outTranscript, String& outErr) {
    File wav = LittleFS.open(REC_PATH, "r");
    if (!wav) { outErr = "No audio file"; return false; }
    size_t wavSize = wav.size();

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(15);

    if (!client.connect("api.groq.com", 443)) {
        wav.close();
        outErr = "TLS connect failed";
        return false;
    }

    const String boundary = "----StickStudyBoundary9876";
    String head =
        "--" + boundary + "\r\n"
        "Content-Disposition: form-data; name=\"model\"\r\n\r\n"
        "whisper-large-v3-turbo\r\n"
        "--" + boundary + "\r\n"
        "Content-Disposition: form-data; name=\"response_format\"\r\n\r\n"
        "json\r\n"
        "--" + boundary + "\r\n"
        "Content-Disposition: form-data; name=\"file\"; filename=\"rec.wav\"\r\n"
        "Content-Type: audio/wav\r\n\r\n";

    String tail = "\r\n--" + boundary + "--\r\n";
    size_t totalLen = head.length() + wavSize + tail.length();

    client.print("POST /openai/v1/audio/transcriptions HTTP/1.1\r\n");
    client.print("Host: api.groq.com\r\n");
    client.print("Authorization: Bearer " + cfg.groqApiKey + "\r\n");
    client.print("Content-Type: multipart/form-data; boundary=" + boundary + "\r\n");
    client.print("Content-Length: " + String(totalLen) + "\r\n");
    client.print("Connection: close\r\n\r\n");
    client.print(head);

    uint8_t chunk[1024];
    while (wav.available()) {
        size_t n = wav.read(chunk, sizeof(chunk));
        if (n > 0) client.write(chunk, n);
    }
    wav.close();
    client.print(tail);

    int code = 0;
    String body = readHttpBody(client, code);
    client.stop();

    if (code != 200) {
        String msg = extractJsonField(body, "message");
        outErr = (code == 401) ? "Invalid API Key" :
                 (code == 429) ? "Rate limit (429)" :
                 (msg.length() ? msg : ("STT HTTP " + String(code)));
        return false;
    }

    outTranscript = extractJsonField(body, "text");
    outTranscript.trim();
    if (outTranscript.length() == 0) {
        outErr = "No speech heard";
        return false;
    }
    return true;
}

// =============================================================================
// Step 2: Send Transcript -> Groq LLM (openai/gpt-oss-20b)
// =============================================================================
static bool groqAskTutor(const String& question, String& outReply, String& outErr) {
    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(15);

    if (!client.connect("api.groq.com", 443)) {
        outErr = "TLS connect failed";
        return false;
    }

    String sysPrompt =
        "You are a concise pocket study tutor on a 160x82 screen. "
        "Give a clear, accurate answer in plain ASCII under 95 words. "
        "Do not use markdown bold, headers, LaTeX, or emojis.";

    String payload =
        "{\"model\":\"" + cfg.groqModel + "\","
        "\"messages\":["
        "{\"role\":\"system\",\"content\":\"" + jsonEscapeStr(sysPrompt) + "\"},"
        "{\"role\":\"user\",\"content\":\"" + jsonEscapeStr(question) + "\"}"
        "],\"max_tokens\":220,\"temperature\":0.4}";

    client.print("POST /openai/v1/chat/completions HTTP/1.1\r\n");
    client.print("Host: api.groq.com\r\n");
    client.print("Authorization: Bearer " + cfg.groqApiKey + "\r\n");
    client.print("Content-Type: application/json\r\n");
    client.print("Content-Length: " + String(payload.length()) + "\r\n");
    client.print("Connection: close\r\n\r\n");
    client.print(payload);

    int code = 0;
    String body = readHttpBody(client, code);
    client.stop();

    if (code != 200) {
        String msg = extractJsonField(body, "message");
        outErr = (code == 401) ? "Invalid API Key" :
                 (code == 429) ? "Rate limit (429)" :
                 (msg.length() ? msg : ("AI HTTP " + String(code)));
        return false;
    }

    outReply = extractJsonField(body, "content");
    outReply.trim();
    if (outReply.length() == 0) {
        outErr = "Empty AI reply";
        return false;
    }
    return true;
}

// =============================================================================
// Paginated AI Answer Reader (1x/2x Font Zoom + Save Q&A to LittleFS)
// =============================================================================
static std::vector<size_t> buildAiPages(const String& content, int cols, int rows) {
    std::vector<size_t> starts;
    starts.push_back(0);
    size_t pos = 0, len = content.length();
    int row = 0;

    while (pos < len) {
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
        row++;
        if (row >= rows && pos < len) {
            starts.push_back(pos);
            row = 0;
        }
    }
    return starts;
}

static void renderAiPage(const String& content, size_t startOffset, uint8_t textSize, int cols, int rows) {
    uint16_t bgMain = uiBg();
    gfx->fillRect(0, BODY_Y, SCREEN_W, BODY_H, bgMain);
    gfx->setTextSize(textSize);
    gfx->setTextColor(uiText(), bgMain);

    int linePitch = (textSize == 1) ? 11 : 19;
    int yBase = BODY_Y + 3;
    size_t pos = startOffset, len = content.length();

    for (int row = 0; row < rows && pos < len; row++) {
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
        size_t lineEnd = pos;
        if (col == cols && pos < len && content[pos] != '\n' && content[pos] != ' ' &&
            lastSpace != (size_t)-1 && lastSpace > lineStart) {
            lineEnd = lastSpace;
            pos = lastSpace + 1;
        } else {
            while (pos < len && content[pos] == ' ' && col == cols) pos++;
        }
        String line;
        for (size_t i = lineStart; i < lineEnd; i++) {
            if (content[i] != '\n') line += content[i];
        }
        gfx->setCursor(4, yBase + row * linePitch);
        gfx->print(line);
    }
}

static void saveAiNoteToFiles(const String& fullText) {
    char fname[32];
    snprintf(fname, sizeof(fname), "/ai_%lu.txt", (unsigned long)(millis() / 1000));
    File f = LittleFS.open(fname, "w");
    if (f) {
        f.print(fullText);
        f.close();
        halBeep(2000, 30);
        uiDrawFooter("Saved to Files!");
        delay(800);
    }
}

static void showAiResultViewer(const String& question, const String& reply) {
    String combined = sanitizeAiText("Q: " + question + "\n\nA: " + reply);
    uint8_t textSize = 1;
    int cols = 25, rows = 5;
    auto pages = buildAiPages(combined, cols, rows);
    uint16_t totalPages = max((size_t)1, pages.size());
    uint16_t curPage = 0;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            gfx->fillScreen(uiBg());
            uiDrawHeader("AI Tutor");
            renderAiPage(combined, pages[curPage], textSize, cols, rows);
            char foot[32];
            snprintf(foot, sizeof(foot), "P%u/%u A:%ux H-A:Save", curPage + 1, totalPages, textSize);
            uiDrawFooter(foot);
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_LONG) {
            return;
        } else if (ev == BTN_B_SHORT) {
            if (curPage + 1 < totalPages) { curPage++; redraw = true; }
        } else if (ev == BTN_C_SHORT) {
            if (curPage > 0) { curPage--; redraw = true; }
        } else if (ev == BTN_A_SHORT) {
            size_t curOffset = pages[curPage];
            textSize = (textSize == 1) ? 2 : 1;
            cols = (textSize == 1) ? 25 : 12;
            rows = (textSize == 1) ? 5 : 3;
            pages = buildAiPages(combined, cols, rows);
            totalPages = max((size_t)1, pages.size());
            curPage = 0;
            for (uint16_t i = 0; i < totalPages; i++) {
                if (pages[i] <= curOffset) curPage = i;
                else break;
            }
            halBeep(1500, 15);
            redraw = true;
        } else if (ev == BTN_A_LONG) {
            saveAiNoteToFiles(combined);
            redraw = true;
        }
        halCheckIdleAndSleep();
        delay(12);
    }
}

// =============================================================================
// Main AI App Entry Point
// =============================================================================
void appAiRun() {
    g_sleepInhibit = true;

    if (cfg.groqApiKey.length() < 10) {
        uiDrawMessage("AI Tutor", "No Groq API key!", "Add key in OTA WebUI", COL_YELLOW);
        uiDrawFooter("C: Back");
        while (true) {
            BtnEvent ev = halPollButtons();
            if (ev == BTN_C_SHORT || ev == BTN_C_LONG || ev == BTN_A_SHORT) {
                g_sleepInhibit = false;
                return;
            }
            delay(15);
        }
    }

    if (WiFi.status() != WL_CONNECTED) {
        if (cfg.wifiSsid.length() > 0) {
            uiDrawMessage("AI Wi-Fi", "Connecting Wi-Fi...", cfg.wifiSsid.c_str(), uiPrimary());
            WiFi.mode(WIFI_STA);
            WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
            uint32_t st = millis();
            while (WiFi.status() != WL_CONNECTED && (millis() - st) < 10000) {
                if (halPollButtons() == BTN_C_SHORT) break;
                delay(150);
            }
        }
        if (WiFi.status() != WL_CONNECTED && !wifiScanAndPick()) {
            g_sleepInhibit = false;
            return;
        }
    }

    String lastQuestion = "";
    String lastReply = "";
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            uint16_t cBg = uiCardBg();
            uint16_t prim = uiPrimary();

            gfx->fillScreen(bgMain);
            uiDrawHeader("AI Voice Tutor");

            gfx->fillRoundRect(6, 16, SCREEN_W - 12, 34, 4, cBg);
            gfx->drawRoundRect(6, 16, SCREEN_W - 12, 34, 4, prim);

            gfx->setTextSize(1);
            gfx->setTextColor(prim, cBg);
            gfx->setCursor(16, 22);
            gfx->print("HOLD Btn A to Speak");
            gfx->setTextColor(COL_GRAY, cBg);
            gfx->setCursor(16, 35);
            gfx->print("B:Type   C:Last Reply");

            gfx->setTextColor(COL_GRAY, bgMain);
            gfx->setCursor(6, 56);
            gfx->printf("Mic:%u/%u G:%ux %s",
                cfg.micClkPin, cfg.micDataPin, cfg.micGain, cfg.micDsr16 ? "16S" : "8S");

            uiDrawFooter("Hold A:Talk  H-C:Exit");
        }

        if (digitalRead(PIN_BTN_A) == LOW) {
            delay(40);
            if (digitalRead(PIN_BTN_A) == LOW) {
                uint32_t dur = 0;
                String recReason;
                if (!recordVoiceToWav(dur, recReason)) {
                    uiDrawMessage("Mic Notice", recReason.c_str(), "Tune in Settings>Mic", COL_YELLOW);
                    delay(1400);
                    redraw = true;
                    continue;
                }

                uiDrawMessage("AI Tutor", "1/2 Transcribing...", "Groq Whisper Turbo", uiPrimary());
                String transcript, err;
                if (!groqTranscribeWav(transcript, err)) {
                    LittleFS.remove(REC_PATH);
                    uiDrawMessage("STT Error", err.c_str(), "Check Settings>Mic", COL_RED);
                    delay(1600);
                    redraw = true;
                    continue;
                }
                LittleFS.remove(REC_PATH);

                String qPreview = sanitizeAiText(transcript);
                if (qPreview.length() > 24) qPreview = qPreview.substring(0, 24) + "..";
                uiDrawMessage("AI Tutor", "2/2 Thinking...", qPreview.c_str(), COL_GREEN);

                String reply;
                if (!groqAskTutor(transcript, reply, err)) {
                    uiDrawMessage("AI Error", err.c_str(), "Check Wi-Fi / Quota", COL_RED);
                    delay(1600);
                    redraw = true;
                    continue;
                }

                lastQuestion = transcript;
                lastReply = reply;
                halBeep(1900, 25);
                showAiResultViewer(lastQuestion, lastReply);
                redraw = true;
            }
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_LONG) {
            g_sleepInhibit = false;
            return;
        } else if (ev == BTN_B_SHORT) {
            String typedQ = "";
            if (uiKeyboardInput("Ask AI", typedQ, false) && typedQ.length() > 0) {
                uiDrawMessage("AI Tutor", "Thinking...", typedQ.substring(0, 24).c_str(), uiPrimary());
                String reply, err;
                if (groqAskTutor(typedQ, reply, err)) {
                    lastQuestion = typedQ;
                    lastReply = reply;
                    halBeep(1900, 25);
                    showAiResultViewer(lastQuestion, lastReply);
                } else {
                    uiDrawMessage("AI Error", err.c_str(), "", COL_RED);
                    delay(1500);
                }
            }
            redraw = true;
        } else if (ev == BTN_C_SHORT && lastReply.length() > 0) {
            showAiResultViewer(lastQuestion, lastReply);
            redraw = true;
        }

        delay(12);
    }
}
