#include "Relay_Button.h"
#include "LCD.h"       // LCD_ForceRefresh()
#include <stdint.h>
#include "Sensors.h"   // g_moist, g_tempC, g_lux
#include <RTClib.h>
extern RTC_DS3231 rtc; // defined in main .ino
#include "time.h"
#include "Logger.h"    // log sang Google Sheets

// =================== Cấu hình chống dội & anti-repeat ===================
static const uint16_t DEBOUNCE_MS        = 30;  // có thể giảm 30ms nếu muốn nhanh hơn
static const uint16_t PRESS_COOLDOWN_MS  = 120;  // có thể giảm 120ms nếu muốn nhanh hơn

// =================== Trạng thái toàn cục (định nghĩa thật tại đây) ===================
volatile bool g_autoMode = false;
bool r1=false, r2=false, r3=false, r4=false;

// showSensorUI từ LCD.cpp: dùng để đổi giao diện
extern bool showSensorUI;

// =================== Helper ===================
static inline bool isPressedLevel(int level) {
  return BTN_ACTIVE_LOW ? (level == LOW) : (level == HIGH);
}

static inline void applyRelayPin(uint8_t pin, bool on) {
  digitalWrite(pin, on ? RELAY_ON : RELAY_OFF);
}

static inline void syncAllRelays() {
  applyRelayPin(RELAY1, r1);
  applyRelayPin(RELAY2, r2);
  applyRelayPin(RELAY3, r3);
  applyRelayPin(RELAY4, r4);
}

// ====== Season Profiles (Xuân/Hạ/Thu/Đông) ======
static SeasonProfile s_profiles[4] = {
  /* SPRING */ {35,65, 30,27, 200,500},
  /* SUMMER */ {45,75, 30,28, 300,600},
  /* AUTUMN */ {30,40, 29,26, 250,500},
  /* WINTER */ {25,35, 27,24, 150,300}
};

void RB_SetSeasonProfiles(const SeasonProfile profiles[4]) {
  for (int i=0;i<4;i++) s_profiles[i] = profiles[i];
}

static inline Season seasonFromMonth(uint8_t m) {
  if (m>=3 && m<=5) return SPRING;   // Mar-May
  if (m>=6 && m<=8) return SUMMER;   // Jun-Aug
  if (m>=9 && m<=11) return AUTUMN;  // Sep-Nov
  return WINTER;                     // Dec-Feb
}

// =================== Lớp Button gọn ===================
struct Button {
  uint8_t  pin = 0;
  bool     stable = false;
  bool     raw    = false;
  uint32_t lastChange = 0;
  uint32_t lastAccept = 0;

  void init(uint8_t p) {
    pin = p;
    if (BTN_ACTIVE_LOW) pinMode(pin, INPUT_PULLUP);
    else                pinMode(pin, INPUT);
    int lv = digitalRead(pin);
    raw = stable = isPressedLevel(lv);
    lastChange = millis();
    lastAccept = 0;
  }

  // Trả về true đúng 1 lần trên mỗi nhấn (rising) sau debounce + cooldown
  bool rising() {
    bool v = isPressedLevel(digitalRead(pin));
    uint32_t now = millis();

    if (v != raw) {
      raw = v;
      lastChange = now;
    }
    if ((now - lastChange) < DEBOUNCE_MS) return false;

    if (v != stable) {
      bool isRising = (v == true && stable == false);
      stable = v;
      if (isRising && (now - lastAccept) >= PRESS_COOLDOWN_MS) {
        lastAccept = now;
        return true;
      }
    }
    return false;
  }
};

// =================== Nút bấm ===================
static Button bRelays[4]; // BTN1..BTN4
static Button bMode;      // BTN_MODE
static Button bUI;        // BTN_UI

// =================== API ===================
void RB_SetAuto(bool on) {
  if (g_autoMode == on) return;
  g_autoMode = on;
  LCD_ForceRefresh();   // cho LCD redraw "AUTO/MANUAL"
  // Chỉ ghi vào cột Relay (bỏ Event & State)
  Logger_EnqueueEvent("", g_autoMode ? "MODE=AUTO" : "MODE=MANUAL", "");
}

bool RB_IsManual() { return !g_autoMode; }
bool RB_IsAuto()   { return g_autoMode;  }

void RB_SetRelay1(bool on) {
  if (r1 == on) return;
  r1 = on; applyRelayPin(RELAY1, r1);
  Logger_EnqueueEvent("", r1 ? "R1=ON" : "R1=OFF", "");
}
void RB_SetRelay2(bool on) {
  if (r2 == on) return;
  r2 = on; applyRelayPin(RELAY2, r2);
  Logger_EnqueueEvent("", r2 ? "R2=ON" : "R2=OFF", "");
}
void RB_SetRelay3(bool on) {
  if (r3 == on) return;
  r3 = on; applyRelayPin(RELAY3, r3);
  Logger_EnqueueEvent("", r3 ? "R3=ON" : "R3=OFF", "");
}
void RB_SetRelay4(bool on) {
  if (r4 == on) return;
  r4 = on; applyRelayPin(RELAY4, r4);
  Logger_EnqueueEvent("", r4 ? "R4=ON" : "R4=OFF", "");
}

void RB_ToggleRelay1() { RB_SetRelay1(!r1); }
void RB_ToggleRelay2() { RB_SetRelay2(!r2); }
void RB_ToggleRelay3() { RB_SetRelay3(!r3); }
void RB_ToggleRelay4() { RB_SetRelay4(!r4); }

// =================== Khởi tạo ===================
void RB_Init() {
  // Relay outputs
  pinMode(RELAY1, OUTPUT);
  pinMode(RELAY2, OUTPUT);
  pinMode(RELAY3, OUTPUT);
  pinMode(RELAY4, OUTPUT);
  r1 = r2 = r3 = r4 = false;
  syncAllRelays();

  // Buttons
  bRelays[0].init(BTN1);
  bRelays[1].init(BTN2);
  bRelays[2].init(BTN3);
  bRelays[3].init(BTN4);
  bMode.init(BTN_MODE);
  bUI.init(BTN_UI);
}

// =================== AUTO theo mùa (pump/fan/light) ===================
static void RB_AutoApply() {
  // Lấy tháng: ưu tiên system time (SNTP), không thì dùng DS3231
  uint8_t m = 7;
  struct tm ti;
  if (getLocalTime(&ti, 0)) {
    m = ti.tm_mon + 1;           // 0..11 -> 1..12
  } else {
    DateTime now = rtc.now();    // fallback DS3231
    m = now.month();
  }

  Season ssn = seasonFromMonth(m);
  const SeasonProfile& S = s_profiles[ssn];

  static bool pump=false, fan=false, light=false;

  // Pump theo soil moisture (hysteresis)
  if (!pump && g_moist <= S.soil_on)      pump = true;
  else if (pump && g_moist >= S.soil_off) pump = false;

  // Fan theo nhiệt độ
  if (!fan && g_tempC >= S.temp_on)       fan = true;
  else if (fan && g_tempC <= S.temp_off)  fan = false;

  // Light theo lux
  if (!light && g_lux <= S.lux_on)        light = true;
  else if (light && g_lux >= S.lux_off)   light = false;

  // Apply ra chân + cập nhật r1..r3 để LCD hiển thị
  bool old_r1 = r1, old_r2 = r2, old_r3 = r3;
  r1 = fan;   applyRelayPin(RELAY1, r1);
  r2 = light; applyRelayPin(RELAY2, r2);
  r3 = pump;  applyRelayPin(RELAY3, r3);
  // RELAY4 để trống

  // (Tùy chọn) Nếu muốn log gộp khi AUTO đổi: ghi vào cột Relay
  if (old_r1 != r1 || old_r2 != r2 || old_r3 != r3) {
    char stateBuf[48];
    snprintf(stateBuf, sizeof(stateBuf), "AUTO:F=%d L=%d P=%d", r1?1:0, r2?1:0, r3?1:0);
    Logger_EnqueueEvent("", stateBuf, "");
  }
}

// =================== Manual-only phần relay ===================
void RB_TaskManual() {
  if (g_autoMode) return;

  void (*toggles[4])() = { RB_ToggleRelay1, RB_ToggleRelay2, RB_ToggleRelay3, RB_ToggleRelay4 };
  for (int i = 0; i < 4; ++i) {
    if (bRelays[i].rising()) {
      toggles[i]();        // toggle relay i
    }
  }
}

// =================== Tick ===================
void RB_Task() {
  // MODE: auto <-> manual
  if (bMode.rising()) {
    RB_SetAuto(!g_autoMode);
  }

  // UI: main <-> sensor (để trước nhánh AUTO để UI luôn phản hồi)
  if (bUI.rising()) {
    showSensorUI = !showSensorUI;
    LCD_ForceRefresh();
  }

  // AUTO ưu tiên: áp dụng & thoát
  if (g_autoMode) {
    RB_AutoApply();
    return;
  }

  // MANUAL
  RB_TaskManual();
}
