#pragma once
#include <Arduino.h>
#include <esp32-hal-rmt.h>

// 这是可用跳线搭建的参考接法。底板已固定布线时，按原理图改下面的编号。
// 只调用项目所需的 begin 函数。各模块接口互相独立。
namespace board {
constexpr int KEYS[] = {32, 33, 25, 26};  // 一端接 GND
constexpr int BUZZER = 27;
constexpr int DATA_PIN = 18, CLOCK_PIN = 19, LATCH_PIN = 23;
constexpr int TEMP_PIN = 4, RGB_PIN = 13;
constexpr int FAN_PWM = 16, FAN_IN2 = 17;
constexpr int RELAY_PIN = 14;
constexpr bool RELAY_HIGH = true;
constexpr bool DIGITS_HIGH = true, SEGMENTS_HIGH = false;
constexpr bool SHIFT_DIGITS_FIRST = true, REVERSE_DIGITS = false;

inline void beginKeys() {
  for (int pin : KEYS) pinMode(pin, INPUT_PULLUP);
}
inline bool down(int i) {
  return i >= 0 && i < 4 && digitalRead(KEYS[i]) == LOW;
}
inline bool pressed(int i) {
  struct State { bool sample, stable; uint32_t since; };
  static State keys[4] = {};
  if (i < 0 || i >= 4) return false;
  State &key = keys[i];
  bool value = down(i);
  if (value != key.sample) {
    key.sample = value;
    key.since = millis();
  }
  if (key.stable == value || millis() - key.since < 22) return false;
  key.stable = value;
  return value;
}
inline void beep(int hz, int ms) {
  if (hz > 0 && ms > 0) tone(BUZZER, hz, ms);
  else noTone(BUZZER);
}

// 两片串联 74HC595，段数据从低位到高位依次为 a b c d e f g dp。
// 用独立任务轮流刷新四位。刷新数据是一个对齐的 32 位字。
static volatile uint32_t frame = 0x40404040;
static constexpr uint8_t digits[] = {0x3f,0x06,0x5b,0x4f,0x66,0x6d,0x7d,0x07,0x7f,0x6f};
inline void refreshDisplay(void *) {
  int position = 0;
  for (;;) {
    uint8_t select = 1U << (REVERSE_DIGITS ? 3 - position : position);
    uint8_t segments = frame >> (position * 8);
    if (!SEGMENTS_HIGH) segments = ~segments;
    if (!DIGITS_HIGH) select = ~select;
    digitalWrite(LATCH_PIN, LOW);
    shiftOut(DATA_PIN, CLOCK_PIN, MSBFIRST, SHIFT_DIGITS_FIRST ? select : segments);
    shiftOut(DATA_PIN, CLOCK_PIN, MSBFIRST, SHIFT_DIGITS_FIRST ? segments : select);
    digitalWrite(LATCH_PIN, HIGH);
    position = (position + 1) % 4;
    vTaskDelay(max(1UL, (unsigned long)pdMS_TO_TICKS(2)));
  }
}
inline void beginDisplay() {
  static bool started = false;
  if (started || DATA_PIN < 0) return;
  pinMode(DATA_PIN, OUTPUT);
  pinMode(CLOCK_PIN, OUTPUT);
  pinMode(LATCH_PIN, OUTPUT);
  started = xTaskCreate(refreshDisplay, "display", 2304, nullptr, 2, nullptr) == pdPASS;
  if (!started) Serial.println("Display task failed");
}
inline void dashes() { frame = 0x40404040; }
inline void formatNumber(int value, bool tenths, bool zeroPad) {
  if (value < -999 || value > 9999) { dashes(); return; }
  uint32_t result = 0;
  int remaining = abs(value);
  bool sign = value < 0;
  for (int i = 3; i >= 0; --i) {
    uint8_t pattern = 0;
    if (remaining || i == 3 || zeroPad || (i == 2 && tenths)) {
      pattern = digits[remaining % 10];
      remaining /= 10;
    } else if (sign) {
      pattern = 0x40;
      sign = false;
    }
    if (i == 2 && tenths) pattern |= 0x80;
    result |= uint32_t(pattern) << (8 * i);
  }
  frame = result;
}
inline void showNumber(int value) { formatNumber(value, false, false); }
inline void showTime(int a, int b) { formatNumber(a*100+b, false, true); }
inline void showTemp(float t) {
  if (isfinite(t) && t >= -55 && t <= 125) formatNumber(lroundf(t*10), true, false);
  else dashes();
}

// WS2812B，GRB 数据顺序。20 MHz RMT，每位 25 个时钟。
static uint32_t strip[5] = {};
static bool rgbReady = false;
inline void flushPixels() {
  if (!rgbReady) return;
  rmt_data_t wave[121] = {};
  int n = 0;
  for (uint32_t rgb : strip) {
    for (int bit = 23; bit >= 0; --bit) {
      const bool one = rgb & (1UL << bit);
      wave[n].level0 = 1;
      wave[n].duration0 = one ? 16 : 8;
      wave[n].level1 = 0;
      wave[n++].duration1 = one ? 9 : 17;
    }
  }
  wave[n].duration0 = 4000;
  wave[n].duration1 = 4000;
  rmtWrite(RGB_PIN, wave, n+1, RMT_WAIT_FOR_EVER);
}
inline uint32_t grb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint32_t(g) << 16) | (uint32_t(r) << 8) | b;
}
inline void color(uint8_t r, uint8_t g, uint8_t b) {
  for (auto &value : strip) value = grb(r,g,b);
  flushPixels();
}
inline void pixel(int i, uint8_t r, uint8_t g, uint8_t b) {
  if (i < 0 || i >= 5) return;
  strip[i] = grb(r,g,b);
  flushPixels();
}
inline void beginPixels() {
  rgbReady = rmtInit(RGB_PIN, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 20000000);
  if (!rgbReady) Serial.println("RGB init failed");
  color(0,0,0);
}
inline void beginFan() {
  pinMode(FAN_IN2, OUTPUT);
  digitalWrite(FAN_IN2, LOW);
  pinMode(FAN_PWM, OUTPUT);
  digitalWrite(FAN_PWM, LOW);
  if (!ledcAttach(FAN_PWM, 20000, 8)) Serial.println("Fan PWM failed");
  ledcWrite(FAN_PWM,0);
}
inline void fan(int percent) {
  ledcWrite(FAN_PWM, constrain(percent,0,100)*255/100);
}
inline void relay(bool on) { digitalWrite(RELAY_PIN, on == RELAY_HIGH ? HIGH : LOW); }
inline void beginRelay() {
  pinMode(RELAY_PIN, OUTPUT);
  relay(false);
}

// 单个 DS18B20，独立 3.3 V 供电，DQ 用 4.7 kΩ 上拉。跳过 ROM 选择。
// 只在每个时隙的关键部分关中断。转换期间主循环可继续响应。
static portMUX_TYPE oneWireMux = portMUX_INITIALIZER_UNLOCKED;
inline bool resetBus() {
  digitalWrite(TEMP_PIN, LOW);
  delayMicroseconds(490);
  portENTER_CRITICAL(&oneWireMux);
  digitalWrite(TEMP_PIN, HIGH);
  delayMicroseconds(68);
  bool present = !digitalRead(TEMP_PIN);
  portEXIT_CRITICAL(&oneWireMux);
  delayMicroseconds(420);
  return present && digitalRead(TEMP_PIN);
}
inline void writeByte(uint8_t data) {
  for (int i = 0; i < 8; ++i) {
    bool one = data & (1 << i);
    portENTER_CRITICAL(&oneWireMux);
    digitalWrite(TEMP_PIN, LOW);
    delayMicroseconds(one ? 5 : 62);
    digitalWrite(TEMP_PIN, HIGH);
    portEXIT_CRITICAL(&oneWireMux);
    delayMicroseconds(one ? 62 : 6);
  }
}
inline uint8_t readByte() {
  uint8_t result = 0;
  for (int i = 0; i < 8; ++i) {
    portENTER_CRITICAL(&oneWireMux);
    digitalWrite(TEMP_PIN, LOW);
    delayMicroseconds(2);
    digitalWrite(TEMP_PIN, HIGH);
    delayMicroseconds(10);
    if (digitalRead(TEMP_PIN)) result |= 1 << i;
    portEXIT_CRITICAL(&oneWireMux);
    delayMicroseconds(55);
  }
  return result;
}
inline float readTemperature() {
  if (!resetBus()) return NAN;
  writeByte(0xcc);
  writeByte(0xbe);
  uint8_t data[9], crc = 0;
  for (auto &v : data) {
    v = readByte();
    crc ^= v;
    for (int j = 0; j < 8; ++j) crc = (crc >> 1) ^ ((crc & 1) ? 0x8c : 0);
  }
  if (crc || data[7] != 0x10) return NAN;
  int16_t raw = int16_t(data[0] | (data[1] << 8));
  float t = raw / 16.0f;
  return t >= -55 && t <= 125 ? t : NAN;
}
inline void beginTemp() {
  pinMode(TEMP_PIN, OUTPUT_OPEN_DRAIN);
  digitalWrite(TEMP_PIN, HIGH);
}
inline float temperature() {
  static float last = NAN;
  static uint32_t due = 0;
  static bool pending = false;
  if (int32_t(millis() - due) < 0) return last;
  if (pending) last = readTemperature();
  pending = resetBus();
  if (pending) {
    writeByte(0xcc);
    writeByte(0x44);
  } else last = NAN;
  due = millis() + 800;
  return last;
}
}
