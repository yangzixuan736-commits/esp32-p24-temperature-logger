#include "Board.h"
#include "Settings.h"
#include <SPI.h>
#include <SD.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_timer.h>
#include <esp_random.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

// 这些引脚与其他示例的数码管重叠。本项目不启动数码管。
constexpr int CARD_CS = 5, CARD_SCK = 18, CARD_MISO = 19, CARD_MOSI = 23;
constexpr char CSV_PATH[] = "/P24TEMP.CSV";
constexpr char HEADER[] = "boot_id,uptime_s,time_utc8,temp_c,status";
constexpr uint64_t INTERVAL_MS = 60000;
char bootId[16] = {};
bool mounted = false, ntpStarted = false;
uint64_t nextLog = 0;
uint32_t lastRetry = 0;

void assignBootId() {
  // 每次启动只写一次计数。存储不可用时用临时随机编号区分记录。
  Preferences prefs;
  if (prefs.begin("p24logger", false)) {
    uint32_t id = prefs.getUInt("boots", 0) + 1;
    if (prefs.putUInt("boots", id) == sizeof(id)) {
      snprintf(bootId, sizeof(bootId), "B%lu", (unsigned long)id);
    }
    prefs.end();
  }
  if (!bootId[0]) {
    snprintf(bootId, sizeof(bootId), "R%08lX", (unsigned long)esp_random());
    Serial.println("# NVS unavailable, using a random boot id");
  }
}

void updateNetwork() {
  if (!SSID[0]) return;
  if (WiFi.status() == WL_CONNECTED) {
    if (!ntpStarted) {
      configTime(8L * 3600, 0, "ntp.aliyun.com", "pool.ntp.org", "time.cloudflare.com");
      ntpStarted = true;
    }
  } else if (millis() - lastRetry >= 20000) {
    lastRetry = millis();
    WiFi.reconnect();
  }
}

bool mountCard() {
  if (!SD.begin(CARD_CS, SPI, 4000000, "/sd")) {
    Serial.println("# SD unavailable");
    return false;
  }
  // 已有同名文件时先核对表头，避免给其他格式的文件追加数据。
  if (SD.exists(CSV_PATH)) {
    File old = SD.open(CSV_PATH, FILE_READ);
    if (!old) return false;
    if (old.size() > 0) {
      char first[sizeof(HEADER) + 2] = {};
      size_t n = old.readBytesUntil('\n', first, sizeof(first) - 1);
      if (n && first[n - 1] == '\r') first[n - 1] = 0;
      if (strcmp(first, HEADER) != 0) {
        old.close();
        Serial.println("# P24TEMP.CSV has an unexpected header");
        return false;
      }
    }
    old.close();
  }
  return true;
}

bool appendCsv(const char *row) {
  if (!mounted) mounted = mountCard();
  if (!mounted) return false;
  // 通过 ESP32 的 VFS 检查实际写入、同步和关闭的返回值。
  char path[48];
  snprintf(path, sizeof(path), "/sd%s", CSV_PATH);
  int fd = open(path, O_CREAT | O_RDWR, 0666);
  if (fd < 0) return false;
  off_t end = lseek(fd, 0, SEEK_END);
  bool ok = end >= 0;
  const char *prefix = "";
  if (end == 0) {
    prefix = HEADER;
  } else if (end > 0) {
    // 若上次写入中断，保留旧行并补齐行尾，防止新记录粘到残缺记录上。
    char last = 0;
    ok = lseek(fd, end - 1, SEEK_SET) == end - 1 && read(fd, &last, 1) == 1;
    if (ok && last != '\n') {
      prefix = last == '\r' ? "\n" : "\r\n";
      Serial.println("# Repaired missing final newline, check previous row");
    }
  }
  char block[192];
  int length = snprintf(block, sizeof(block), "%s%s%s\r\n", prefix, end == 0 ? "\r\n" : "", row);
  if (length <= 0 || length >= int(sizeof(block))) ok = false;
  if (ok) ok = write(fd, block, size_t(length)) == length;
  if (ok) ok = fsync(fd) == 0;
  if (close(fd) != 0) ok = false;
  return ok;
}

void recordSample(uint64_t uptimeMs, float t) {
  char stamp[24] = {}, degrees[16] = {}, row[112];
  time_t epoch = time(nullptr);
  struct tm local = {};
  if (ntpStarted && epoch >= 1704067200 && localtime_r(&epoch, &local)) {
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &local);
  }
  if (isfinite(t)) snprintf(degrees, sizeof(degrees), "%.2f", t);
  snprintf(row, sizeof(row), "%s,%llu,%s,%s,%s", bootId,
           (unsigned long long)(uptimeMs / 1000), stamp, degrees,
           isfinite(t) ? "OK" : "SENSOR_ERROR");
  Serial.println(row);
  if (!appendCsv(row)) {
    SD.end();
    mounted = false;
    Serial.println("# SD write failed. Serial only. Retrying next minute.");
  } else Serial.println("# SD saved");
}

void setup() {
  Serial.begin(115200);
  board::beginTemp();
  board::temperature();  // 开始首次转换
  SPI.begin(CARD_SCK, CARD_MISO, CARD_MOSI, CARD_CS);
  assignBootId();
  if (SSID[0]) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(SSID, PASS);
    lastRetry = millis();
  }
  Serial.println(HEADER);
  nextLog = uint64_t(esp_timer_get_time()) / 1000 + 1200;
}

void loop() {
  updateNetwork();
  float t = board::temperature();
  uint64_t now = uint64_t(esp_timer_get_time()) / 1000;
  if (now >= nextLog) {
    // 跳过错过的采样点，不用同一个读数填补过去的时间。
    nextLog += ((now - nextLog) / INTERVAL_MS + 1) * INTERVAL_MS;
    recordSample(now, t);
  }
  delay(10);
}
