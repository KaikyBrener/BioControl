#pragma once
// LittleFS em memória (testes no PC).
#include "Arduino.h"
#include <map>
#include <memory>
#include <set>

struct FakeFsDados {
  std::map<std::string, std::string> arquivos;
  std::set<std::string> pastas;
  bool montado = false;
  bool falhaMontar = false;
  void limpar() { arquivos.clear(); pastas.clear(); montado = false; falhaMontar = false; }
};
extern FakeFsDados fakeFs;

class File {
 public:
  File() {}
  explicit operator bool() const { return valido_; }
  bool isDirectory() const { return dir_; }
  const char* name() const { return caminho_.c_str(); }
  size_t size() const { return valido_ && !dir_ ? fakeFs.arquivos[caminho_].size() : 0; }
  void close() { valido_ = false; }
  bool available() { return valido_ && !dir_ && pos_ < fakeFs.arquivos[caminho_].size(); }
  String readStringUntil(char fim) {
    std::string& c = fakeFs.arquivos[caminho_];
    std::string r;
    while (pos_ < c.size() && c[pos_] != fim) r += c[pos_++];
    if (pos_ < c.size()) pos_++;
    return String(r);
  }
  int read(uint8_t* buf, size_t n) {
    std::string& c = fakeFs.arquivos[caminho_];
    size_t k = 0;
    while (k < n && pos_ < c.size()) buf[k++] = (uint8_t)c[pos_++];
    return (int)k;
  }
  size_t print(const String& s) { fakeFs.arquivos[caminho_] += s.std(); return s.length(); }
  size_t print(const char* s) { fakeFs.arquivos[caminho_] += s; return strlen(s); }
  size_t print(char c) { fakeFs.arquivos[caminho_] += c; return 1; }
  File openNextFile() {
    if (!dir_) return File();
    while (idx_ < lista_.size()) {
      File f; f.valido_ = true; f.caminho_ = lista_[idx_++]; return f;
    }
    return File();
  }

  bool valido_ = false, dir_ = false;
  std::string caminho_;
  size_t pos_ = 0;
  std::vector<std::string> lista_;
  size_t idx_ = 0;
};

struct FakeLittleFS {
  bool begin(bool = false) { if (fakeFs.falhaMontar) return false; fakeFs.montado = true; return true; }
  bool exists(const String& p) { return fakeFs.arquivos.count(p.std()) || fakeFs.pastas.count(p.std()); }
  bool mkdir(const String& p) { fakeFs.pastas.insert(p.std()); return true; }
  bool remove(const String& p) { return fakeFs.arquivos.erase(p.std()) > 0; }
  bool rename(const String& a, const String& b) {
    auto it = fakeFs.arquivos.find(a.std()); if (it == fakeFs.arquivos.end()) return false;
    fakeFs.arquivos[b.std()] = it->second; fakeFs.arquivos.erase(a.std()); return true;
  }
  File open(const String& p, const char* modo = "r") {
    File f; std::string c = p.std(); f.caminho_ = c;
    if (fakeFs.pastas.count(c)) {
      f.valido_ = true; f.dir_ = true;
      std::string pref = c + "/";
      for (auto& kv : fakeFs.arquivos) if (kv.first.compare(0, pref.size(), pref) == 0) f.lista_.push_back(kv.first);
      return f;
    }
    if (modo[0] == 'r') { if (!fakeFs.arquivos.count(c)) return File(); f.valido_ = true; return f; }
    if (modo[0] == 'w') fakeFs.arquivos[c] = "";
    else fakeFs.arquivos[c];   // 'a'
    f.valido_ = true;
    return f;
  }
};
extern FakeLittleFS LittleFS;
