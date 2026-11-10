#pragma once
// Mini "Arduino" para rodar a lógica do firmware no PC (testes). Só o que o projeto usa.
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#ifndef PROGMEM
#define PROGMEM
#endif
#define INPUT_PULLUP 2
#define HIGH 1
#define LOW 0

// ---- tempo simulado: os testes controlam o relógio ----
extern uint32_t fake_millis_valor;
inline uint32_t millis() { return fake_millis_valor; }
template <typename T> inline T constrain(T x, T a, T b) { return x < a ? a : (x > b ? b : x); }
inline uint32_t esp_random() { return (uint32_t)rand() * 2654435761u; }
inline void delay(uint32_t ms) { fake_millis_valor += ms; }
inline void delayMicroseconds(uint32_t) {}
inline void pinMode(int, int) {}
extern int fake_pino_botao;
inline int digitalRead(int) { return fake_pino_botao; }
inline void digitalWrite(int, int) {}
inline void ledcAttach(int, int, int) {}
inline void ledcSetup(int, int, int) {}
inline void ledcAttachPin(int, int) {}
inline void ledcWrite(int, int) {}

class String {
 public:
  String() {}
  String(const char* s) : s_(s ? s : "") {}
  String(const std::string& s) : s_(s) {}
  String(char c) : s_(1, c) {}
  String(int v) : s_(std::to_string(v)) {}
  String(unsigned v) : s_(std::to_string(v)) {}
  String(long v) : s_(std::to_string(v)) {}
  String(unsigned long v) : s_(std::to_string(v)) {}
  String(unsigned char v) : s_(std::to_string((unsigned)v)) {}
  String(unsigned short v) : s_(std::to_string((unsigned)v)) {}

  size_t length() const { return s_.size(); }
  const char* c_str() const { return s_.c_str(); }
  void reserve(size_t n) { s_.reserve(n); }
  char operator[](size_t i) const { return i < s_.size() ? s_[i] : 0; }
  char& operator[](size_t i) { return s_[i]; }

  String& operator+=(const String& o) { s_ += o.s_; return *this; }
  String& operator+=(const char* o) { s_ += o; return *this; }
  String& operator+=(char c) { s_ += c; return *this; }
  bool concat(const char* p, unsigned int n) { s_.append(p, n); return true; }
  bool concat(const String& o) { s_ += o.s_; return true; }
  bool concat(char c) { s_ += c; return true; }

  friend String operator+(const String& a, const String& b) { String r(a); r += b; return r; }
  friend String operator+(const String& a, const char* b) { String r(a); r += b; return r; }
  friend String operator+(const char* a, const String& b) { String r(a); r += b; return r; }
  friend String operator+(const String& a, char b) { String r(a); r += b; return r; }

  bool operator==(const String& o) const { return s_ == o.s_; }
  bool operator==(const char* o) const { return s_ == o; }
  bool operator!=(const String& o) const { return s_ != o.s_; }
  bool operator!=(const char* o) const { return s_ != o; }
  bool operator<(const String& o) const { return s_ < o.s_; }

  void replace(const String& de, const String& para) {
    if (de.s_.empty()) return;
    size_t p = 0;
    while ((p = s_.find(de.s_, p)) != std::string::npos) { s_.replace(p, de.s_.size(), para.s_); p += para.s_.size(); }
  }
  void trim() {
    size_t a = 0, b = s_.size();
    while (a < b && isspace((unsigned char)s_[a])) a++;
    while (b > a && isspace((unsigned char)s_[b - 1])) b--;
    s_ = s_.substr(a, b - a);
  }
  String substring(size_t de) const { return de >= s_.size() ? String() : String(s_.substr(de)); }
  String substring(size_t de, size_t ate) const {
    if (de >= s_.size() || ate <= de) return String();
    return String(s_.substr(de, ate - de));
  }
  int indexOf(char c, size_t de = 0) const { size_t p = s_.find(c, de); return p == std::string::npos ? -1 : (int)p; }
  int indexOf(const String& t, size_t de = 0) const { size_t p = s_.find(t.s_, de); return p == std::string::npos ? -1 : (int)p; }
  int lastIndexOf(char c) const { size_t p = s_.rfind(c); return p == std::string::npos ? -1 : (int)p; }
  bool startsWith(const String& t) const { return s_.compare(0, t.s_.size(), t.s_) == 0; }
  bool endsWith(const String& t) const { return s_.size() >= t.s_.size() && s_.compare(s_.size() - t.s_.size(), t.s_.size(), t.s_) == 0; }
  void toLowerCase() { for (auto& c : s_) c = (char)tolower((unsigned char)c); }
  long toInt() const { return strtol(s_.c_str(), nullptr, 10); }
  void remove(size_t i, size_t n = 0xFFFFFFFF) { if (i < s_.size()) s_.erase(i, n); }
  const std::string& std() const { return s_; }

 private:
  std::string s_;
};

struct FakeSerial {
  void begin(unsigned long) {}
  void println(const String& s) { if (silencioso) return; printf("%s\n", s.c_str()); }
  void println(const char* s) { if (silencioso) return; printf("%s\n", s); }
  void println() { if (silencioso) return; printf("\n"); }
  void println(int v) { if (silencioso) return; printf("%d\n", v); }
  void print(const String& s) { if (silencioso) return; printf("%s", s.c_str()); }
  bool silencioso = true;
};
extern FakeSerial Serial;

struct HardwareSerial {
  void begin(unsigned long, int = 0, int = 0, int = 0) {}
  HardwareSerial(int = 0) {}
};
#define SERIAL_8N1 0
