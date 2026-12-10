#include "ai_app.h"
#include "hal.h"
#include "ui.h"
#include "wifi_ota.h"
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <driver/i2s.h>
#include <esp_heap_caps.h>

#define MIC_RATE      16000
#define REC_PATH      "/rec.wav"
#define MAX_REC_MS    8000
#define MAX_HTTP_BODY 6144

// =============================================================================
// Universal URL Parser (supports https:// and http:// + auto-completes base URLs)
// =============================================================================
struct ParsedUrl {
    bool isHttps;
    String host;
    uint16_t port;
    String path;
};

static bool parseEndpointUrl(String rawUrl, const char* defaultSuffix, ParsedUrl& out) {
    rawUrl.trim();
    if (rawUrl.startsWith("https://")) {
        out.isHttps = true;
        out.port = 443;
        rawUrl = rawUrl.substring(8);
    } else if (rawUrl.startsWith("http://")) {
        out.isHttps = false;
        out.port = 80;
        rawUrl = rawUrl.substring(7);
    } else {
        return false;
    }

    int slash = rawUrl.indexOf('/');
    String hostPort = (slash >= 0) ? rawUrl.substring(0, slash) : rawUrl;
    out.path = (slash >= 0) ? rawUrl.substring(slash) : "/";

    int colon = hostPort.indexOf(':');
    if (colon >= 0) {
        out.host = hostPort.substring(0, colon);
        out.port = (uint16_t)hostPort.substring(colon + 1).toInt();
        if (out.port == 0) out.port = out.isHttps ? 443 : 80;
    } else {
        out.host = hostPort;
    }

    if (out.host.length() < 3) return false;

    if (defaultSuffix && defaultSuffix[0] != '\0') {
        String pLow = out.path;
        pLow.toLowerCase();
        if (pLow == "/" || pLow.endsWith("/v1") || pLow.endsWith("/v1/") ||
            pLow.endsWith("/openai") || pLow.endsWith("/openai/")) {
            if (!out.path.endsWith("/")) out.path += "/";
            out.path += defaultSuffix;
        }
    }
    return true;
}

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
// JSON Helpers (zero-copy C-buffer parser & prompt escaper)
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

static String extractJsonField(const char* json, const char* key) {
    if (!json) return "";
    String pat = String("\"") + key + "\"";
    const char* p = json;

    while (true) {
        const char* kPos = strstr(p, pat.c_str());
        if (!kPos) return "";
        const char* colon = strchr(kPos + pat.length(), ':');
        if (!colon) return "";

        const char* cur = colon + 1;
        while (*cur == ' ' || *cur == '\t' || *cur == '\r' || *cur == '\n') cur++;
        if (*cur == '\0') return "";

        if (*cur != '"') {
            p = cur + 1;
            continue;
        }

        String out;
        out.reserve(512);
        cur++;
        while (*cur != '\0') {
            char c = *cur;
            if (c == '\\' && *(cur + 1) != '\0') {
                char nxt = *(cur + 1);
                if (nxt == '"' || nxt == '\\' || nxt == '/') { out += nxt; cur += 2; }
                else if (nxt == 'n' || nxt == 'r') { out += '\n'; cur += 2; }
                else if (nxt == 't') { out += ' '; cur += 2; }
                else if (nxt == 'u' && strlen(cur) >= 6) {
                    char hex[5] = { cur[2], cur[3], cur[4], cur[5], '\0' };
                    uint16_t cp = (uint16_t)strtol(hex, nullptr, 16);
                    if (cp >= 32 && cp <= 126) out += (char)cp;
                    else if (cp == 0x00B0) out += "deg";
                    else if (cp == 0x00B2) out += "^2";
                    else if (cp == 0x00D7) out += "*";
                    else if (cp == 0x2212 || cp == 0x2013) out += "-";
                    cur += 6;
                } else {
                    cur += 2;
                }
            } else if (c == '"') {
                break;
            } else {
                out += c;
                cur++;
            }
        }
        return out;
    }
}

// =============================================================================
// Shared Configurable PDM I2S Driver Init & Warmup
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
// Live Microphone VU Meter Test (Settings -> Microphone)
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
        if (ev == BTN_C_SHORT || ev == BTN_C_LONG || ev == BTN_A_SHORT) break;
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
    i2s_driver_uninstall(I2S_NUM_0);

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
// Zero-Fragmentation HTTP/HTTPS Body Reader
// =============================================================================
static char* allocResponseBuf(size_t size) {
    char* buf = nullptr;
    if (psramFound()) {
        buf = (char*)heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (!buf) {
        buf = (char*)malloc(size);
    }
    if (buf) buf[0] = '\0';
    return buf;
}

static size_t readHttpBodyToBuf(Client& client, int& outCode, char* outBuf, size_t maxBufSize) {
    outCode = 0;
    if (!outBuf || maxBufSize < 2) return 0;
    outBuf[0] = '\0';

    uint32_t t0 = millis();
    while (!client.available() && client.connected() && (millis() - t0) < 25000) {
        delay(15);
    }
    if (!client.available()) return 0;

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

    size_t written = 0;
    size_t cap = maxBufSize - 1;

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
            uint8_t tmp[256];
            while (rem > 0) {
                uint32_t wt = millis();
                while (!client.available() && client.connected() && (millis() - wt) < 6000) delay(5);
                if (!client.available()) break;
                int toRead = (rem > (long)sizeof(tmp)) ? sizeof(tmp) : (int)rem;
                int got = client.read(tmp, toRead);
                if (got <= 0) break;
                if (written < cap) {
                    size_t copyLen = min((size_t)got, cap - written);
                    memcpy(outBuf + written, tmp, copyLen);
                    written += copyLen;
                }
                rem -= got;
            }
            client.readStringUntil('\n');
        }
    } else {
        uint32_t wt = millis();
        uint8_t tmp[256];
        while ((client.connected() || client.available()) && (millis() - wt) < 10000) {
            while (client.available()) {
                wt = millis();
                int got = client.read(tmp, sizeof(tmp));
                if (got > 0 && written < cap) {
                    size_t copyLen = min((size_t)got, cap - written);
                    memcpy(outBuf + written, tmp, copyLen);
                    written += copyLen;
                }
            }
            delay(5);
        }
    }
    outBuf[written] = '\0';
    return written;
}

// =============================================================================
// Step 1: Universal OpenAI-Compatible STT (uses cfg.sttUrl, cfg.sttKey, cfg.sttModel)
// =============================================================================
static bool transcribeWavCustom(String& outTranscript, String& outErr) {
    ParsedUrl u;
    if (!parseEndpointUrl(cfg.sttUrl, "audio/transcriptions", u)) {
        outErr = "Bad STT URL";
        return false;
    }

    File wav = LittleFS.open(REC_PATH, "r");
    if (!wav) { outErr = "No audio file"; return false; }
    size_t wavSize = wav.size();

    char* respBuf = allocResponseBuf(MAX_HTTP_BODY);
    if (!respBuf) {
        wav.close();
        outErr = "Low RAM";
        return false;
    }

    int code = 0;
    {
        WiFiClientSecure tlsClient;
        WiFiClient plainClient;
        Client* client = nullptr;

        if (u.isHttps) {
            tlsClient.setInsecure();
            tlsClient.setTimeout(25);
            if (!tlsClient.connect(u.host.c_str(), u.port)) {
                wav.close();
                free(respBuf);
                outErr = "STT TLS failed";
                return false;
            }
            client = &tlsClient;
        } else {
            plainClient.setTimeout(25);
            if (!plainClient.connect(u.host.c_str(), u.port)) {
                wav.close();
                free(respBuf);
                outErr = "STT connect fail";
                return false;
            }
            client = &plainClient;
        }

        String modelName = cfg.sttModel.length() ? cfg.sttModel : "whisper-large-v3-turbo";
        const String boundary = "----StickStudyBoundary9876";
        String head =
            "--" + boundary + "\r\n"
            "Content-Disposition: form-data; name=\"model\"\r\n\r\n" +
            modelName + "\r\n"
            "--" + boundary + "\r\n"
            "Content-Disposition: form-data; name=\"response_format\"\r\n\r\n"
            "json\r\n"
            "--" + boundary + "\r\n"
            "Content-Disposition: form-data; name=\"file\"; filename=\"rec.wav\"\r\n"
            "Content-Type: audio/wav\r\n\r\n";

        String tail = "\r\n--" + boundary + "--\r\n";
        size_t totalLen = head.length() + wavSize + tail.length();

        client->print("POST " + u.path + " HTTP/1.1\r\n");
        client->print("Host: " + u.host + "\r\n");
        if (cfg.sttKey.length() > 0) {
            client->print("Authorization: Bearer " + cfg.sttKey + "\r\n");
        }
        client->print("Content-Type: multipart/form-data; boundary=" + boundary + "\r\n");
        client->print("Content-Length: " + String(totalLen) + "\r\n");
        client->print("Connection: close\r\n\r\n");
        client->print(head);

        uint8_t chunk[1024];
        while (wav.available()) {
            size_t n = wav.read(chunk, sizeof(chunk));
            if (n > 0) client->write(chunk, n);
        }
        wav.close();
        client->print(tail);

        readHttpBodyToBuf(*client, code, respBuf, MAX_HTTP_BODY);
        client->stop();
    }

    if (code != 200) {
        String msg = extractJsonField(respBuf, "message");
        free(respBuf);
        outErr = (code == 401 || code == 403) ? "Bad STT Key" :
                 (code == 429) ? "STT Quota (429)" :
                 (msg.length() ? msg.substring(0, 24) : ("STT HTTP " + String(code)));
        return false;
    }

    outTranscript = extractJsonField(respBuf, "text");
    free(respBuf);
    outTranscript.trim();
    if (outTranscript.length() == 0) {
        outErr = "No speech heard";
        return false;
    }
    return true;
}

// =============================================================================
// Step 2: Universal OpenAI-Compatible LLM (uses cfg.llmUrl, cfg.llmKey, cfg.llmModel)
// =============================================================================
static bool sendLlmOnce(const ParsedUrl& u, const String& question, bool includeReasoningEffort,
                        String& outReply, int& outCode, String& outErrMsg) {
    char* respBuf = allocResponseBuf(MAX_HTTP_BODY);
    if (!respBuf) {
        outCode = -2;
        return false;
    }

    {
        WiFiClientSecure tlsClient;
        WiFiClient plainClient;
        Client* client = nullptr;

        if (u.isHttps) {
            tlsClient.setInsecure();
            tlsClient.setTimeout(25);
            if (!tlsClient.connect(u.host.c_str(), u.port)) {
                free(respBuf);
                outCode = -1;
                return false;
            }
            client = &tlsClient;
        } else {
            plainClient.setTimeout(25);
            if (!plainClient.connect(u.host.c_str(), u.port)) {
                free(respBuf);
                outCode = -1;
                return false;
            }
            client = &plainClient;
        }

        String sysPrompt =
            "You are a clear, accurate pocket study tutor on a 160x82 screen. "
            "Answer in plain ASCII under 110 words. "
            "Do not use markdown bold, headers, LaTeX dollars, or emojis.";

        String modelName = cfg.llmModel.length() ? cfg.llmModel : "openai/gpt-oss-20b";
        String payload = "{\"model\":\"" + jsonEscapeStr(modelName) + "\",";
        if (includeReasoningEffort) {
            payload += "\"reasoning_effort\":\"low\",";
        }
        payload += "\"messages\":["
                   "{\"role\":\"system\",\"content\":\"" + jsonEscapeStr(sysPrompt) + "\"},"
                   "{\"role\":\"user\",\"content\":\"" + jsonEscapeStr(question) + "\"}"
                   "],\"max_tokens\":420,\"temperature\":0.4}";

        client->print("POST " + u.path + " HTTP/1.1\r\n");
        client->print("Host: " + u.host + "\r\n");
        if (cfg.llmKey.length() > 0) {
            client->print("Authorization: Bearer " + cfg.llmKey + "\r\n");
        }
        client->print("Content-Type: application/json\r\n");
        if (u.host.indexOf("openrouter.ai") >= 0) {
            client->print("HTTP-Referer: https://github.com/StickStudy-FW\r\n");
            client->print("X-Title: StickStudy\r\n");
        }
        client->print("Content-Length: " + String(payload.length()) + "\r\n");
        client->print("Connection: close\r\n\r\n");
        client->print(payload);
        payload = "";

        readHttpBodyToBuf(*client, outCode, respBuf, MAX_HTTP_BODY);
        client->stop();
    }

    bool ok = false;
    if (outCode == 200) {
        outReply = extractJsonField(respBuf, "content");
        outReply.trim();
        ok = (outReply.length() > 0);
    } else {
        outErrMsg = extractJsonField(respBuf, "message");
    }

    free(respBuf);
    return ok;
}

static bool askAiTutorCustom(const String& question, String& outReply, String& outErr) {
    ParsedUrl u;
    if (!parseEndpointUrl(cfg.llmUrl, "chat/completions", u)) {
        outErr = "Bad LLM URL";
        return false;
    }

    String mLow = cfg.llmModel;
    mLow.toLowerCase();
    bool tryReasoning = (mLow.indexOf("gpt-oss") >= 0 ||
                         mLow.startsWith("o1") || mLow.startsWith("o3") || mLow.startsWith("o4"));

    int code = 0;
    String errMsg;
    bool ok = sendLlmOnce(u, question, tryReasoning, outReply, code, errMsg);

    if (!ok && tryReasoning && code == 400) {
        ok = sendLlmOnce(u, question, false, outReply, code, errMsg);
    }

    if (ok) return true;

    if (code == -2) {
        outErr = "Low RAM";
    } else if (code == -1) {
        outErr = "LLM connect fail";
    } else if (code == 200) {
        outErr = "Empty AI reply";
    } else if (code == 401 || code == 403) {
        outErr = "Bad LLM API Key";
    } else if (code == 429) {
        outErr = "LLM Quota (429)";
    } else {
        outErr = errMsg.length() ? errMsg.substring(0, 24) : ("AI HTTP " + String(code));
    }
    return false;
}

// =============================================================================
// Context-Preserving Paginated AI Reader
// - 4 roomy lines at 1x (14px pitch) or 3 lines at 2x (19px pitch)
// - Pressing Next Page carries the previous page's LAST line to the TOP line!
// - Save Q&A directly into File Manager (/ai_...txt) with custom filename option
// =============================================================================
static std::vector<size_t> buildAiLines(const String& content, int cols) {
    std::vector<size_t> lines;
    size_t pos = 0, len = content.length();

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

static void renderAiLinesWindow(const String& content, const std::vector<size_t>& lines,
                                int topLine, uint8_t textSize, int cols, int rows) {
    uint16_t bgMain = uiBg();
    uint16_t txtCol = uiText();
    uint16_t prim   = uiPrimary();

    gfx->fillRect(0, BODY_Y, SCREEN_W, BODY_H, bgMain);
    gfx->setTextSize(textSize);

    int linePitch = (textSize == 1) ? 14 : 19;
    int yBase     = BODY_Y + 3;
    size_t len    = content.length();
    int totalLines = (int)lines.size();
    int ansSplit  = content.indexOf("\n\nA:");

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
            if (content[i] != '\n') line += content[i];
        }

        bool isQuestionLine = (ansSplit >= 0 && (int)lineStart < ansSplit);
        gfx->setTextColor(isQuestionLine ? prim : txtCol, bgMain);
        gfx->setCursor(4, yBase + r * linePitch);
        gfx->print(line);
    }

    if (totalLines > rows) {
        int trackH = BODY_H - 6;
        int thumbH = max(6, (rows * trackH) / totalLines);
        int maxTop = totalLines - rows;
        int thumbY = BODY_Y + 3 + ((topLine * (trackH - thumbH)) / max(1, maxTop));
        gfx->drawFastVLine(SCREEN_W - 2, BODY_Y + 3, trackH, uiSecondary());
        gfx->fillRect(SCREEN_W - 3, thumbY, 2, thumbH, prim);
    }
}

static String makeAutoAiFilename(const String& question) {
    String slug = "ai_";
    for (size_t i = 0; i < question.length() && slug.length() < 16; i++) {
        char c = question[i];
        if (isalnum((unsigned char)c)) {
            slug += (char)tolower((unsigned char)c);
        } else if (c == ' ' && !slug.endsWith("_")) {
            slug += '_';
        }
    }
    if (slug.length() <= 3) {
        char buf[20];
        snprintf(buf, sizeof(buf), "ai_%lu", (unsigned long)(millis() / 1000));
        slug = String(buf);
    }
    while (slug.endsWith("_")) slug.remove(slug.length() - 1);
    slug += ".txt";
    return slug;
}

static void saveAiNoteToFiles(const String& question, const String& fullText) {
    String fname = makeAutoAiFilename(question);
    if (!uiKeyboardInput("Save As", fname, false)) return;
    fname.trim();
    if (fname.length() == 0) fname = makeAutoAiFilename(question);
    fname.replace("/", "_");
    fname.replace("\\", "_");
    if (!fname.endsWith(".txt")) fname += ".txt";
    if (fname.length() > 28) fname = fname.substring(0, 24) + ".txt";

    String fullPath = "/" + fname;
    File f = LittleFS.open(fullPath, "w");
    if (f) {
        f.print(fullText);
        f.close();
        halBeep(2000, 35);
        uiDrawMessage("Saved to Files", fname.c_str(), "View in Files app", COL_GREEN);
        delay(1000);
    } else {
        halBeep(400, 100);
        uiDrawMessage("Save Failed", "Storage full?", "", COL_RED);
        delay(1000);
    }
}

static void showAiResultViewer(const String& question, const String& reply) {
    String combined = sanitizeAiText("Q: " + question + "\n\nA: " + reply);
    uint8_t textSize = 1;
    int cols = 24, rows = 4; // 4 roomy lines at 14px pitch; 1 line carries over per page
    auto lines = buildAiLines(combined, cols);
    int topLine = 0;
    bool redraw = true;

    while (true) {
        int totalLines = (int)lines.size();
        int step = max(1, rows - 1); // Keep previous page's last line at top of next page
        int totalPages = (totalLines <= rows) ? 1 : (1 + (totalLines - rows + step - 1) / step);
        int curPage = (topLine == 0) ? 1 : (1 + (topLine + step - 1) / step);
        if (curPage > totalPages) curPage = totalPages;

        if (redraw) {
            redraw = false;
            gfx->fillScreen(uiBg());
            uiDrawHeader("AI Tutor");
            renderAiLinesWindow(combined, lines, topLine, textSize, cols, rows);
            char foot[32];
            snprintf(foot, sizeof(foot), "P%d/%d A:%ux H-A:Save", curPage, totalPages, textSize);
            uiDrawFooter(foot);
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_C_LONG) {
            return;
        } else if (ev == BTN_B_SHORT) {
            if (topLine + rows < totalLines) {
                topLine += step;
                if (topLine > totalLines - rows) topLine = totalLines - rows;
                redraw = true;
            }
        } else if (ev == BTN_C_SHORT) {
            if (topLine > 0) {
                topLine -= step;
                if (topLine < 0) topLine = 0;
                redraw = true;
            }
        } else if (ev == BTN_A_SHORT) {
            size_t curOffset = lines[topLine];
            textSize = (textSize == 1) ? 2 : 1;
            cols = (textSize == 1) ? 24 : 12;
            rows = (textSize == 1) ? 4 : 3;
            lines = buildAiLines(combined, cols);
            topLine = 0;
            for (int i = 0; i < (int)lines.size(); i++) {
                if (lines[i] <= curOffset) topLine = i;
                else break;
            }
            halBeep(1500, 15);
            redraw = true;
        } else if (ev == BTN_A_LONG) {
            saveAiNoteToFiles(question, combined);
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

    if (cfg.llmUrl.length() < 8 || (cfg.llmKey.length() < 4 && cfg.llmUrl.startsWith("https://"))) {
        uiDrawMessage("AI Tutor", "Configure STT & LLM", "Open OTA WebUI on phone", COL_YELLOW);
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
            String mShow = "AI:" + cfg.llmModel;
            if (mShow.length() > 25) mShow = mShow.substring(0, 25);
            gfx->print(mShow);

            uiDrawFooter("Hold A:Talk  H-C:Exit");
        }

        if (digitalRead(PIN_BTN_A) == LOW) {
            delay(40);
            if (digitalRead(PIN_BTN_A) == LOW) {
                if (cfg.sttUrl.length() < 8 || (cfg.sttKey.length() < 4 && cfg.sttUrl.startsWith("https://"))) {
                    uiDrawMessage("STT Missing", "Add STT Key & URL", "in OTA WebUI first", COL_YELLOW);
                    delay(1400);
                    redraw = true;
                    continue;
                }

                uint32_t dur = 0;
                String recReason;
                if (!recordVoiceToWav(dur, recReason)) {
                    uiDrawMessage("Mic Notice", recReason.c_str(), "Tune in Settings>Mic", COL_YELLOW);
                    delay(1400);
                    redraw = true;
                    continue;
                }

                uiDrawMessage("AI Tutor", "1/2 Transcribing...", cfg.sttModel.substring(0, 24).c_str(), uiPrimary());
                String transcript, err;
                if (!transcribeWavCustom(transcript, err)) {
                    LittleFS.remove(REC_PATH);
                    uiDrawMessage("STT Error", err.c_str(), "Check STT in WebUI", COL_RED);
                    delay(1800);
                    redraw = true;
                    continue;
                }
                LittleFS.remove(REC_PATH);

                String qPreview = sanitizeAiText(transcript);
                if (qPreview.length() > 24) qPreview = qPreview.substring(0, 24) + "..";
                uiDrawMessage("AI Tutor", "2/2 Thinking...", qPreview.c_str(), COL_GREEN);

                String reply;
                if (!askAiTutorCustom(transcript, reply, err)) {
                    uiDrawMessage("AI Error", err.c_str(), "Check LLM in WebUI", COL_RED);
                    delay(1800);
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
                if (askAiTutorCustom(typedQ, reply, err)) {
                    lastQuestion = typedQ;
                    lastReply = reply;
                    halBeep(1900, 25);
                    showAiResultViewer(lastQuestion, lastReply);
                } else {
                    uiDrawMessage("AI Error", err.c_str(), "Check LLM in WebUI", COL_RED);
                    delay(1800);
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
