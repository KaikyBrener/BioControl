#pragma once
// Sensor biométrico simulado (testes no PC). Os testes controlam: dedo no sensor, qualidade
// da imagem, falta de resposta e o conteúdo da memória.
#include "Arduino.h"
#include <map>

#define FINGERPRINT_OK 0x00
#define FINGERPRINT_PACKETRECIEVEERR 0x01
#define FINGERPRINT_NOFINGER 0x02
#define FINGERPRINT_IMAGEFAIL 0x03
#define FINGERPRINT_IMAGEMESS 0x06
#define FINGERPRINT_NOTFOUND 0x09
#define FINGERPRINT_ENROLLMISMATCH 0x0A
#define FINGERPRINT_BADLOCATION 0x0B

struct SensorSimulado {
  // controlados pelo teste
  bool mudo = false;                 // true: toda chamada falha como "sem resposta"
  bool dedoPresente = false;
  int dedoId = 0;                    // "quem" é o dedo (digitais iguais = mesmo número)
  int imagensRuins = 0;              // próximas N chamadas de image2Tz falham
  uint16_t capacidade = 162;
  int senhaOk = 1;
  int falhasStore = 0;               // storeModel falha N vezes (ex.: flash com erro)
  std::map<int, int> memoria;        // id da posição -> id do dedo
  // contadores
  int chamadasLoadModel = 0;
  int chamadasGetImage = 0;
};
extern SensorSimulado sensorSim;

class Adafruit_Fingerprint {
 public:
  Adafruit_Fingerprint(HardwareSerial* = nullptr) {}
  void begin(uint32_t) {}
  bool verifyPassword() { return !sensorSim.mudo && sensorSim.senhaOk; }
  uint8_t getParameters() { if (sensorSim.mudo) return FINGERPRINT_PACKETRECIEVEERR; capacity = sensorSim.capacidade; return FINGERPRINT_OK; }
  uint8_t getTemplateCount() {
    if (sensorSim.mudo) return FINGERPRINT_PACKETRECIEVEERR;
    templateCount = (uint16_t)sensorSim.memoria.size(); return FINGERPRINT_OK;
  }
  uint8_t getImage() {
    sensorSim.chamadasGetImage++;
    if (sensorSim.mudo) return FINGERPRINT_PACKETRECIEVEERR;
    return sensorSim.dedoPresente ? FINGERPRINT_OK : FINGERPRINT_NOFINGER;
  }
  uint8_t image2Tz(uint8_t slot = 1) {
    if (sensorSim.mudo) return FINGERPRINT_PACKETRECIEVEERR;
    if (sensorSim.imagensRuins > 0) { sensorSim.imagensRuins--; return FINGERPRINT_IMAGEMESS; }
    buffer_[slot == 2 ? 1 : 0] = sensorSim.dedoId; tem_[slot == 2 ? 1 : 0] = true;
    return FINGERPRINT_OK;
  }
  uint8_t createModel() {
    if (sensorSim.mudo) return FINGERPRINT_PACKETRECIEVEERR;
    return buffer_[0] == buffer_[1] ? FINGERPRINT_OK : FINGERPRINT_ENROLLMISMATCH;
  }
  uint8_t storeModel(uint16_t id) {
    if (sensorSim.mudo) return FINGERPRINT_PACKETRECIEVEERR;
    if (sensorSim.falhasStore > 0) { sensorSim.falhasStore--; return 0x18; }
    if (id >= sensorSim.capacidade) return FINGERPRINT_BADLOCATION;
    sensorSim.memoria[id] = buffer_[0]; return FINGERPRINT_OK;
  }
  uint8_t loadModel(uint16_t id) {
    sensorSim.chamadasLoadModel++;
    if (sensorSim.mudo) return FINGERPRINT_PACKETRECIEVEERR;
    if (id >= sensorSim.capacidade) return FINGERPRINT_BADLOCATION;
    auto it = sensorSim.memoria.find(id);
    if (it == sensorSim.memoria.end()) return 0x0C;
    buffer_[0] = it->second; return FINGERPRINT_OK;
  }
  uint8_t deleteModel(uint16_t id) {
    if (sensorSim.mudo) return FINGERPRINT_PACKETRECIEVEERR;
    sensorSim.memoria.erase(id); return FINGERPRINT_OK;
  }
  uint8_t emptyDatabase() {
    if (sensorSim.mudo) return FINGERPRINT_PACKETRECIEVEERR;
    sensorSim.memoria.clear(); return FINGERPRINT_OK;
  }
  // Como na biblioteca real: só procura nas páginas 0..0xA3 (ids < 163)
  uint8_t fingerFastSearch() {
    if (sensorSim.mudo) return FINGERPRINT_PACKETRECIEVEERR;
    for (auto& kv : sensorSim.memoria)
      if (kv.second == buffer_[0] && kv.first <= 0xA3 * 1) { fingerID = kv.first; confidence = 120; return FINGERPRINT_OK; }
    return FINGERPRINT_NOTFOUND;
  }

  uint16_t fingerID = 0, confidence = 0, templateCount = 0, capacity = 0;

 private:
  int buffer_[2] = {-1, -2};
  bool tem_[2] = {false, false};
};
