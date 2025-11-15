#include <LiquidCrystal_I2C.h>

// ==================== BLYNK (MACRO STYLE) ====================
#define BLYNK_TEMPLATE_ID   "TMPL6pxWFny2y"
#define BLYNK_TEMPLATE_NAME "SmartFarm"
#define BLYNK_AUTH_TOKEN    "xNrZbk1FJEE5I_ywHIKZSCGwncH53kZG"

// ===================== Core includes =====================
#include <Arduino.h>
#include <WiFi.h>
#include <Wire.h>
#include <RTClib.h>

#include "LCD.h"
#include "RTC.h"
#include "Relay_Button.h"
#include "Sensors.h"
#include "Logger.h"
#include "BlynkUI.h"   // Blynk UI (token dùng macro ở trên)
#include "Telegram.h"
#include "Alerts.h"

// ===================== Hardware mapping (EDIT to match wiring) =====================
// Relays (active level set by RELAY_ON/RELAY_OFF)
//const int RELAY1 = 25;
//const int RELAY2 = 26;
//const int RELAY3 = 14;
//const int RELAY4 = 27;

const int RELAY1 = 14;
const int RELAY2 = 27;
const int RELAY3 = 26;
const int RELAY4 = 25;
// NOTE: nếu relay board của bạn active-LOW (rất phổ biến), đổi lại:
// const int RELAY_ON = LOW; const int RELAY_OFF = HIGH;
const int RELAY_ON  = HIGH;
const int RELAY_OFF = LOW;

// Buttons (BTN_ACTIVE_LOW=true uses INPUT_PULLUP)
//const int BTN1     = 23;  // Relay1 toggle
//const int BTN2     = 19;  // Relay2 toggle
//const int BTN3     = 18;  // Relay3 toggle
//const int BTN4     = 5;   // Relay4 toggle
//const int BTN_MODE = 32;  // Auto <-> Manual
//const int BTN_UI   = 33;  // UI: Main <-> Sensor

const int BTN1     = 23;  // Relay1 toggle1 18
const int BTN2     = 19;  // Relay2 toggle
const int BTN3     = 18;  // Relay3 toggle5
const int BTN4     = 5;   // Relay4 toggle23
const int BTN_MODE = 32;  // Auto <-> Manual
const int BTN_UI   = 33;  // UI: Main <-> Sensor

// I2C pins for DS3231 & sensors (SDA=21, SCL=22)
#ifndef RTC_SDA_PIN
#define RTC_SDA_PIN 21
#endif
#ifndef RTC_SCL_PIN
#define RTC_SCL_PIN 22
#endif

// ===================== Globals required by modules =====================
LiquidCrystal_I2C lcd(0x27, 20, 4);
RTC_DS3231 rtc;

// Nếu Sensors.cpp đã define bme/lightMeter thì xóa 2 dòng dưới:
Adafruit_BME280 bme;
BH1750         lightMeter;

char g_time[9]  = "--:--:--";     // HH:MM:SS
char g_date[11] = "--/--/----";   // DD/MM/YYYY

// NTP/Timezone (RTC.cpp có thể gọi configTime)
const char* ntpServer          = "time.google.com";
const long  gmtOffset_sec      = 7 * 3600;
const int   daylightOffset_sec = 0;

// UI/sensor state required by LCD.*
bool showSensorUI = false;
int  g_moist = 0;
int  g_tempC = 0;
int  g_pres  = 0;
int  g_hum   = 0;
int  g_lux   = 0;
float g_ph = 0.0;

// Soil calibration (adjust to your sensor)
const int SOIL_PIN     = 34;
const int PH_PIN = 35;
const int SOIL_RAW_DRY = 3200;
const int SOIL_RAW_WET = 1200;

// ===================== Wi-Fi (EDIT) =====================
const char* WIFI_SSID = "DOPECOFFEE134";
const char* WIFI_PASS = "Dopecoffee134";

// ===================== Telegram credentials (EDIT) =====================
const char* TG_BOT_TOKEN = "8347161702:AAEjFdBbQhJUmcl5S50nKBQFGJMERQrORzA";
const char* TG_CHAT_ID   = "7422070591";

// ===================== Google Sheets Logger (EDIT URL) =====================
const char* SHEETS_URL    = "https://script.google.com/macros/s/AKfycbzFiojhNFk0G2l-1gwB5N2dtcP0F2v2BrJiyj8R_K112Ps8UW0aYaIyFjPKwskWgEk/exec";
const char* SHEETS_SECRET = "Tung@2000";
const uint32_t LOG_PERIOD_MS = 5000;   // 5s/snapshot

// ---- ADAPTERS cho BlynkUI.cpp (tối thiểu, không đụng season hiện có) ----
struct AutoThresholds {
  int DAY_START, DAY_END, LIGHT_DAY_START, LIGHT_DAY_END;
  int T_ON_DAY, T_ON_NIGHT, LUX_OK, SOIL_ON, SOIL_OFF;
};
// chỉ để Blynk hiển thị sliders cho đẹp; không dùng trong AUTO
AutoThresholds thr = {6,18, 6,18, 30,27, 300, 35,65};

static bool s_threshManual = false;
void setThreshManual(bool on) { s_threshManual = on; }
void refreshSeasonByDate() { /* no-op: season đã được RB_AutoApply() tự chọn qua seasonFromMonth() */ }

// Cho phép chỉnh sliders ở MANUAL (lưu UI)
void setTOnDay(int v){ thr.T_ON_DAY=v; }
void setTOnNight(int v){ thr.T_ON_NIGHT=v; }
void setLuxOk(int v){ thr.LUX_OK=v; }
void setSoilOn(int v){ thr.SOIL_ON=v; }
void setSoilOff(int v){ thr.SOIL_OFF=v; }

// Điều khiển relay từ Blynk (chỉ chạy khi MANUAL; AUTO bị khóa trong BlynkUI.cpp)
void Relays_Set(int idx, bool state) {
  switch (idx) {
    case 1: RB_SetRelay1(state); break;
    case 2: RB_SetRelay2(state); break;
    case 3: RB_SetRelay3(state); break;
    case 4: RB_SetRelay4(state); break;
  }
}

// (Tuỳ chọn) Hai helper Wi-Fi dùng chung
bool connectWiFiWithTimeout(uint32_t timeout_ms) {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - t0) < timeout_ms) {
    delay(200);
  }
  return WiFi.status() == WL_CONNECTED;
}
void powerOffWiFi() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

// ===================== Tasks =====================
void TaskButtons(void* pv) {
  (void)pv;
  for (;;) {
    RB_Task();               // handle mode/ui toggles + manual relay toggles
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

// ===================== Setup/Loop =====================
static void connectWiFi(uint32_t ms = 10000) {
  connectWiFiWithTimeout(ms);
}

void setup() {
  Serial.begin(115200);
  delay(100);
  esp_reset_reason_t reason = esp_reset_reason();
Serial.printf("Last reset reason: %d\n", reason);
  Serial.println("\nBOOT");

  Wire.begin(RTC_SDA_PIN, RTC_SCL_PIN);

  // Init subsystems
  LCD_Init();
  RB_Init();
  RTC_Init();
  Sensors_Init();
  connectWiFi(8000);
  RTC_SyncNTP(15000);

  // Wi-Fi for SNTP (best effort)
  

  // Blynk init (nếu có Wi-Fi) — dùng token macro
  if (WiFi.status() == WL_CONNECTED) {
    BlynkUI_Init(BLYNK_AUTH_TOKEN, "blynk.cloud", 80);
  }

  // ===== Telegram init + opening =====
  Telegram_Init(TG_BOT_TOKEN, TG_CHAT_ID);
  Telegram_SendPendingRebootNotice();  // gửi thông báo reset nếu có
  // 4) Gửi mở màn (có thể delay 1000–2000ms để TaskRTC fill g_date/g_time chắc chắn)
  delay(5000);
  Telegram_SendHelloOnce();
  // Start tasks
  xTaskCreatePinnedToCore(TaskRTC,     "RTC",     4096,  nullptr, 1, nullptr, APP_CPU_NUM);
  xTaskCreatePinnedToCore(TaskLCD,     "LCD",     4096,  nullptr, 1, nullptr, APP_CPU_NUM);
  xTaskCreatePinnedToCore(TaskButtons, "Buttons", 3072,  nullptr, 3, nullptr, APP_CPU_NUM);
  xTaskCreatePinnedToCore(TaskSensors, "Sensors", 4096,  nullptr, 1, nullptr, APP_CPU_NUM);
  xTaskCreatePinnedToCore(TaskLogger,  "Logger",  12288, nullptr, 1, nullptr, APP_CPU_NUM);
  xTaskCreatePinnedToCore(TaskTelegram, "Telegram", 12288, nullptr, 1, nullptr, APP_CPU_NUM);
  xTaskCreatePinnedToCore(TaskAlerts, "Alerts", 12288, nullptr, 1, nullptr, APP_CPU_NUM);
  LCD_ForceRefresh();
}

void loop() {
  // vòng Blynk (AUTO khóa relay tay đã xử lý sẵn trong BlynkUI.cpp)
  BlynkUI_Run();
  vTaskDelay(pdMS_TO_TICKS(10));
}
