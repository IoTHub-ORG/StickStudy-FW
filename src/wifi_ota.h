#pragma once
#include <Arduino.h>

// Called once on boot if a Wi-Fi SSID is saved and bootWifiAsk is enabled
void wifiBootPrompt();

// Launches the OTA app (Connect Wi-Fi / AP Mode / Change Wi-Fi + WebUI portal)
void appOtaRun();
