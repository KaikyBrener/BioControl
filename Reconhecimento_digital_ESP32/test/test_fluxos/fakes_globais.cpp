// Objetos globais dos fakes (relógio, arquivos em memória, sensor simulado).
#include <Arduino.h>
#include <LittleFS.h>
#include <Adafruit_Fingerprint.h>
#include <WiFi.h>

uint32_t fake_millis_valor = 0;
int fake_pino_botao = 1;
FakeSerial Serial;
FakeFsDados fakeFs;
FakeLittleFS LittleFS;
SensorSimulado sensorSim;
FakeWiFi WiFi;
