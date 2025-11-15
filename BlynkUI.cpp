#include "BlynkUI.h"
#include <BlynkSimpleEsp32.h>
#include <WiFi.h>
#include "RTC.h"
#include "Telegram.h"
// Externs
extern bool g_autoMode;
extern bool r1, r2, r3, r4;
extern int  g_tempC, g_hum, g_pres, g_lux, g_moist;
extern float g_ph;

extern char g_date[11], g_time[9];

extern void refreshSeasonByDate();
extern void setThreshManual(bool on);
extern void setTOnDay(int v);
extern void setTOnNight(int v);
extern void setLuxOk(int v);
extern void setSoilOn(int v);
extern void setSoilOff(int v);
extern void Relays_Set(int idx, bool state);
extern bool Logger_EnqueueEvent(const char* event, const char* relay, const char* state);

struct AutoThresholds {
  int DAY_START; int DAY_END; int LIGHT_DAY_START; int LIGHT_DAY_END;
  int T_ON_DAY; int T_ON_NIGHT; int LUX_OK; int SOIL_ON; int SOIL_OFF;
};
extern AutoThresholds thr;

static BlynkTimer s_timer;
// g_threshManualUI = true: PRESET (V21=ON)
// g_threshManualUI = false: MANUAL (V21=OFF)
static bool g_threshManualUI = false;

static int last_mode=-1, last_r1=-1, last_r2=-1, last_r3=-1, last_r4=-1;
static char lastDate[11] = "--/--/----";

// Helper: trả về tên mùa theo tháng trong g_date ("DD/MM/YYYY")
static const char* currentSeasonName() {
  if (g_date[2]=='/' && g_date[5]=='/') {
    int m = (g_date[3]-'0')*10 + (g_date[4]-'0');
    if (m>=3 && m<=5)   return "XUAN";
    if (m>=6 && m<=8)   return "HA";
    if (m>=9 && m<=11)  return "THU";
    return "DONG"; // 12,1,2
  }
  return "N/A";
}

// Khi ở PRESET (V21=ON) mới sync sliders về giá trị preset trong 'thr'
static void syncThresholdSlidersFromSeason() {
  if (g_threshManualUI) {
    Blynk.virtualWrite(V10, thr.SOIL_ON);
    Blynk.virtualWrite(V11, thr.SOIL_OFF);
    Blynk.virtualWrite(V12, thr.LUX_OK);
    Blynk.virtualWrite(V13, thr.T_ON_DAY);
    Blynk.virtualWrite(V14, thr.T_ON_NIGHT);
  }
}

// --- Gửi gauge (V50..V54) mỗi 20 giây ---
static void pushGaugesToBlynk() {
  if (!Blynk.connected()) return;
  Blynk.virtualWrite(V50, g_tempC);
  Blynk.virtualWrite(V51, g_moist);
  Blynk.virtualWrite(V52, g_lux);
  Blynk.virtualWrite(V53, g_hum);
  Blynk.virtualWrite(V54, g_ph);
}

// --- Gửi trạng thái mode/relay (V1..V5) nhanh 1 giây/lần ---
static void pushStatusToBlynk() {
  if (!Blynk.connected()) return;

  int mode = g_autoMode ? 1 : 0;
  if (mode != last_mode) { last_mode = mode; Blynk.virtualWrite(V1, mode); }
  int v2 = r1 ? 1 : 0; if (v2 != last_r1) { last_r1 = v2; Blynk.virtualWrite(V2, v2); }
  int v3 = r2 ? 1 : 0; if (v3 != last_r2) { last_r2 = v3; Blynk.virtualWrite(V3, v3); }
  int v4 = r3 ? 1 : 0; if (v4 != last_r3) { last_r3 = v4; Blynk.virtualWrite(V4, v4); }
  int v5 = r4 ? 1 : 0; if (v5 != last_r4) { last_r4 = v5; Blynk.virtualWrite(V5, v5); }
}

static void tickDateChange() {
  if (g_date[2]=='/' && g_date[5]=='/') {
    if (strncmp(lastDate, g_date, 10)!=0) {
      strncpy(lastDate, g_date, 10); lastDate[10]='\0';
      refreshSeasonByDate();
      // Nếu đang ở PRESET (V21=ON) thì đẩy preset mới lên sliders
      syncThresholdSlidersFromSeason();

      // NEW: Daily header to Telegram
      const char* season = currentSeasonName();
      char msg[240];
      snprintf(msg, sizeof(msg),
        "📅 NEW DAY — %s\nSeason: %s\nMode: %s\nThr: Tday=%d° | Tnight=%d° | LuxOK=%d | Soil=%d→%d%%\nF/L/P1/P2: %d/%d/%d/%d",
        g_date, season, g_autoMode ? "AUTO" : "MANUAL",
        thr.T_ON_DAY, thr.T_ON_NIGHT, thr.LUX_OK, thr.SOIL_ON, thr.SOIL_OFF,
        r1?1:0, r2?1:0, r3?1:0, r4?1:0
      );
//      Telegram_Enqueue(msg);
//      Telegram_Enqueue("🏁──────────────🏁");
    }
  }
}

BLYNK_CONNECTED() {
  Blynk.syncAll();
  Blynk.virtualWrite(V2, r1 ? 1 : 0);
  Blynk.virtualWrite(V3, r2 ? 1 : 0);
  Blynk.virtualWrite(V4, r3 ? 1 : 0);
  Blynk.virtualWrite(V5, r4 ? 1 : 0);
  syncThresholdSlidersFromSeason();
  Blynk.virtualWrite(V99, 0);

  // Đẩy gauge ngay khi vừa kết nối để có số liệu ban đầu
  pushGaugesToBlynk();
}

BLYNK_WRITE(V1) { g_autoMode = (param.asInt()==1); }

// ĐẢO NGHĨA V21: ON = PRESET (theo mùa), OFF = MANUAL (do người dùng đặt)
BLYNK_WRITE(V21) {
  g_threshManualUI = (param.asInt()==1);  // true = PRESET, false = MANUAL

  if (g_threshManualUI) {
    // V21 = ON: PRESET THEO MÙA
    setThreshManual(false);        // dùng preset
    refreshSeasonByDate();         // nạp preset theo tháng hiện tại
    syncThresholdSlidersFromSeason();
  } else {
    // V21 = OFF: MANUAL (sliders điều khiển trực tiếp)
    setThreshManual(true);
    // không ép sliders; kéo tới đâu áp tới đó qua các setter V10..V14
  }
}

BLYNK_WRITE(V2){ if (!g_autoMode) { Relays_Set(1, param.asInt()==1); Logger_EnqueueEvent("RELAY","1", r1?"ON":"OFF"); } Blynk.virtualWrite(V2, r1?1:0); }
BLYNK_WRITE(V3){ if (!g_autoMode) { Relays_Set(2, param.asInt()==1); Logger_EnqueueEvent("RELAY","2", r2?"ON":"OFF"); } Blynk.virtualWrite(V3, r2?1:0); }
BLYNK_WRITE(V4){ if (!g_autoMode) { Relays_Set(3, param.asInt()==1); Logger_EnqueueEvent("RELAY","3", r3?"ON":"OFF"); } Blynk.virtualWrite(V4, r3?1:0); }
BLYNK_WRITE(V5){ if (!g_autoMode) { Relays_Set(4, param.asInt()==1); Logger_EnqueueEvent("RELAY","4", r4?"ON":"OFF"); } Blynk.virtualWrite(V5, r4?1:0); }

// Sliders: CHỈ áp dụng khi V21 = OFF (manual). Khi V21 = ON (preset) thì trả về preset hiện tại.
BLYNK_WRITE(V10){ if (g_threshManualUI) { Blynk.virtualWrite(V10, thr.SOIL_ON);   return; } setSoilOn(param.asInt()); }
BLYNK_WRITE(V11){ if (g_threshManualUI) { Blynk.virtualWrite(V11, thr.SOIL_OFF);  return; } setSoilOff(param.asInt()); }
BLYNK_WRITE(V12){ if (g_threshManualUI) { Blynk.virtualWrite(V12, thr.LUX_OK);    return; } setLuxOk(param.asInt()); }
BLYNK_WRITE(V13){ if (g_threshManualUI) { Blynk.virtualWrite(V13, thr.T_ON_DAY);  return; } setTOnDay(param.asInt()); }
BLYNK_WRITE(V14){ if (g_threshManualUI) { Blynk.virtualWrite(V14, thr.T_ON_NIGHT); return; } setTOnNight(param.asInt()); }

BLYNK_WRITE(V99){
  if (param.asInt() == 1) {
    Blynk.virtualWrite(V99, 0);

    // Thử sync NTP nhanh; nếu đã có system time hợp lệ sẽ qua rất nhanh
    RTC_SyncNTP(5000);

    // Ghi ngược DS3231 theo GIỜ ĐỊA PHƯƠNG để sau reboot LCD vẫn đúng giờ
    struct tm ti;
    if (getLocalTime(&ti, 300) && RTC_Present()) {
      rtc.adjust(DateTime(ti.tm_year + 1900, ti.tm_mon + 1, ti.tm_mday,
                          ti.tm_hour, ti.tm_min, ti.tm_sec));
    }

    // Cho Blynk xử lý pending trước khi reboot
    Blynk.run();
    delay(200);
    Telegram_MarkReboot("blynk");  // <— thêm dòng này
    delay(100); 
    ESP.restart();
  }
}

void BlynkUI_Init(const char* auth, const char* host, uint16_t port) {
  Blynk.config(auth);
  if (host && port) {
    Blynk.config(auth, host, port);
  }
  Blynk.connect(5000);

  s_timer.setInterval(500,   pushStatusToBlynk);  // mode/relay: 1s
  s_timer.setInterval(20000,  pushGaugesToBlynk);  // gauge: 20s
  s_timer.setInterval(60000,  tickDateChange);     // check đổi ngày
}

void BlynkUI_Run() {
  Blynk.run();
  s_timer.run();
}
