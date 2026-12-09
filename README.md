# StickStudy FW (M5StickC Plus2 — 0.96" ST7735S Mod)

Standalone pocket revision firmware for an M5StickC Plus2 upgraded with a 0.96" ST7735S (`160x82`, `COL_OFS=23`, `ROW_OFS=0`, `BGR=1`, `IPS=0`) display.

## Features
- **OTA (Wi-Fi & Mobile WebUI):** Connect to saved Wi-Fi (with optional boot prompt & credential editing without wiping files) or launch AP Mode (`StickStudy-AP` / `12345678`). Upload notes, convert PDFs to text or diagrams right in your phone's browser, and resize color images to baseline JPEGs (`160x82` or wide pan-and-scroll diagrams).
- **Files & Formula Sheets:** Pinned Formula Sheets at the top, Word-Wrap `.txt` Reader with automatic per-file page memory in NVS, and Color JPEG Viewer with Pan & Scroll + Zoom for wide diagrams.
- **Calculator:** Bruce/Launcher-style cursor grid (`+`, `-`, `*`, `/`, `^`, `√`, `( )`, `±`, decimals) with full operator precedence.
- **Pomodoro Timer:** Configurable focus/break sprint timer with optional buzzer alerts.
- **Settings:** PWM brightness, 6 UI color themes, configurable Auto-Sleep (deep sleep wake on Btn A), Pocket Lock, Wi-Fi management, Reboot, and Power Off.

## Controls
- **Btn A (Front M5):** Select / Open / Press Key / Hold for Context Menu or Unlock
- **Btn B (Right Side):** Next / Down / Right
- **Btn C (Left Side):** Previous / Up / Left / Hold to go Back to Main Menu

## Building on GitHub (No Laptop Needed)
1. Upload all files in this folder to a GitHub repository.
2. Open the **Actions** tab and wait ~1 minute for **Build StickStudy FW** to finish.
3. Open **Releases -> StickStudy FW Latest Build** and download `StickStudy-m5stack-cplus2-M5Launcher.bin` (for M5Launcher WUI/SD) or `StickStudy-m5stack-cplus2-FullFlash-0x0.bin` (for standalone `0x0` flashing).
