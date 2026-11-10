#pragma once
#include "Arduino.h"
#define WIFI_AP 2
struct IPAddress { String toString() const { return "192.168.4.1"; } };
struct FakeWiFi {
  void mode(int) {}
  bool softAP(const char*, const char*, int = 1, int = 0, int = 4) { return true; }
  IPAddress softAPIP() { return IPAddress(); }
  int softAPgetStationNum() { return 1; }
};
extern FakeWiFi WiFi;
