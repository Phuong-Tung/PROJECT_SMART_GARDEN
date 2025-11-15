#include "Telegram.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <Preferences.h>   // lưu lý do reset
#include <time.h>          // getLocalTime()

// ==== EXTERNs từ dự án ====
extern char g_date[11], g_time[9];
extern bool g_autoMode;
extern bool r1, r2, r3, r4;
extern int  g_tempC, g_hum, g_pres, g_lux, g_moist;
extern float g_ph;

extern void Relays_Set(int idx, bool state);
extern void LCD_ForceRefresh();
static bool s_hasRebootedOnce = false;

// ==== Bot client ====if (low == "/reset"
static WiFiClientSecure      s_client;
static UniversalTelegramBot* s_bot = nullptr;
static String                s_chatId;

// ==== Mutex chặn “đụng TLS” giữa các task ====
static SemaphoreHandle_t s_tgMux = nullptr;

// ==== NVS (Preferences) để lưu lý do reset ====
static Preferences s_prefs;
static bool        s_prefsInit = false;

static void tg_storeLastUpdate(uint32_t id){
  if (s_prefsInit) s_prefs.putUInt("last_upd", id);
}
static uint32_t tg_loadLastUpdate(){
  return s_prefsInit ? s_prefs.getUInt("last_upd", 0) : 0;
}


// ---- helpers ----
static int relayNameToIndex(const String& name) {
  String t = name; t.toLowerCase();
  if (t == "fan")   return 1;
  if (t == "light") return 2;
  if (t == "pump")  return 3;
  if (t == "pump2") return 4;
  return 0;
}

static String relaysStateString() {
  char buf[96];
  snprintf(buf, sizeof(buf),
    "Relays: Fan=%d  Light=%d  Pump=%d  Pump2=%d",
    r1?1:0, r2?1:0, r3?1:0, r4?1:0);
  return String(buf);
}

// ---- public API ----
void Telegram_Init(const char* token, const char* chatId) {
  s_client.setInsecure();                      // đơn giản TLS
  static UniversalTelegramBot bot(token, s_client);
  s_bot = &bot;

  s_chatId = chatId ? chatId : "";

  if (!s_tgMux) s_tgMux = xSemaphoreCreateMutex();

  // Mở namespace NVS cho Telegram
  if (!s_prefsInit) {
    s_prefsInit = s_prefs.begin("telegram", false); // RW
  }

  // === NEW: khôi phục last update id để không ăn lại lệnh cũ sau reboot ===
  if (s_prefsInit && s_bot) {
    uint32_t last_upd = s_prefs.getUInt("last_upd", 0);
    s_bot->last_message_received = last_upd;
  }
}


bool Telegram_Enqueue(const char* msg) {
  if (!msg) return false;
  if (!s_bot || s_chatId.length() == 0) return false;
  if (WiFi.status() != WL_CONNECTED) return false;

  bool ok = false;
  if (s_tgMux && xSemaphoreTake(s_tgMux, pdMS_TO_TICKS(2000)) == pdTRUE) {
    ok = s_bot->sendMessage(s_chatId, String(msg), "");
    xSemaphoreGive(s_tgMux);
  }
  // nhả CPU nhẹ để tránh 2 phiên TLS liền nhau
  vTaskDelay(pdMS_TO_TICKS(60));
  return ok;
}

bool Telegram_Enqueue(const String& msg) {   // overload cho String
  return Telegram_Enqueue(msg.c_str());
}

// Lưu lý do reboot vào NVS (để gửi sau khi boot)
void Telegram_MarkReboot(const char* reason) {
  if (!s_prefsInit) return;
  String r = reason ? String(reason) : String("unknown");
  s_prefs.putString("reboot_reason", r);
  // (tuỳ chọn) lưu timestamp
  s_prefs.putUInt("reboot_epoch", (uint32_t)time(nullptr));
}

// Đọc lý do reboot trong NVS & gửi rồi xoá flag
void Telegram_SendPendingRebootNotice() {
  if (!s_prefsInit) return;
  if (!s_bot || s_chatId.length() == 0) return;
  if (WiFi.status() != WL_CONNECTED) return;

  String reason = s_prefs.getString("reboot_reason", "");
  if (reason.length() == 0) return; // không có gì để gửi
  // XÓA NGAY TRƯỚC KHI GỬI để tránh lặp
  s_prefs.remove("reboot_reason");
  s_prefs.remove("reboot_epoch");
  
  // format thời gian (nếu có)
  uint32_t epoch = s_prefs.getUInt("reboot_epoch", 0);
  char stamp[32] = "--/--/---- --:--:--";
  if (epoch != 0) {
    time_t t = (time_t)epoch;
    struct tm ti;
    if (localtime_r(&t, &ti)) {
      strftime(stamp, sizeof(stamp), "%d/%m/%Y %H:%M:%S", &ti);
    }
  } else {
    struct tm ti;
    if (getLocalTime(&ti, 1000)) {
      strftime(stamp, sizeof(stamp), "%d/%m/%Y %H:%M:%S", &ti);
    }
  }

  char msg[256];
  snprintf(msg, sizeof(msg), "♻️ ESP32 vừa reset\n🗓 %s\nLý do: %s", stamp, reason.c_str());
  Telegram_Enqueue(msg);

  // xoá để không gửi lặp
  s_prefs.remove("reboot_reason");
  s_prefs.remove("reboot_epoch");
}

// Gửi mở màn một lần (anh gọi trong setup)
void Telegram_SendHelloOnce() {
  static bool sent = false;
  if (sent) return;
  if (!s_bot || s_chatId.length() == 0) return;
  if (WiFi.status() != WL_CONNECTED) return;

  // Trước khi gửi "online", thử gửi thông báo reset pending (nếu có)
  Telegram_SendPendingRebootNotice();

  // Lấy giờ trực tiếp (không phụ thuộc TaskRTC)
  char stamp[32] = "--/--/---- --:--:--";
  struct tm ti;
  if (getLocalTime(&ti, 1000)) {
    strftime(stamp, sizeof(stamp), "%d/%m/%Y %H:%M:%S", &ti);
  }

  char hello[260];
  snprintf(hello, sizeof(hello),
    "🚀 ESP32 online\n🗓 %s\nMode: %s\nRelays: Fan=%d Light=%d Pump=%d Pump2=%d",
    stamp, g_autoMode ? "AUTO" : "MANUAL",
    r1?1:0, r2?1:0, r3?1:0, r4?1:0);

  Telegram_Enqueue(hello);
  sent = true;
}

// ---- task FreeRTOS: poll lệnh + tránh race bằng mutex ----
void TaskTelegram(void* pv) {
  (void)pv;
  uint32_t lastPoll = 0;

  for (;;) {
    if (s_bot && WiFi.status() == WL_CONNECTED && (millis() - lastPoll) >= 1500) {
      lastPoll = millis();

      int n = 0;
      if (s_tgMux && xSemaphoreTake(s_tgMux, pdMS_TO_TICKS(2000)) == pdTRUE) {
        n = s_bot->getUpdates(s_bot->last_message_received + 1);
        xSemaphoreGive(s_tgMux);
      } else {
        vTaskDelay(pdMS_TO_TICKS(50));
        continue;
      }

      for (int i = 0; i < n; i++) {
        // Lọc chat ID (nếu có set)
        if (s_chatId.length() && s_bot->messages[i].chat_id != s_chatId) continue;

        String txt = s_bot->messages[i].text; txt.trim();
        String low = txt; low.toLowerCase();

        if (low == "/help" || low == "help") {
          Telegram_Enqueue(
            "🤖 Commands:\n"
            "/status\n"
            "/mode auto | /mode manual\n"
            "/relay <fan|light|pump|pump2> <on|off>\n"
            "/ping\n"
            "/reset"
          );
          continue;
        }

        if (low == "/status" || low == "status") {
          char buf[360];
          snprintf(buf, sizeof(buf),
            "📊 STATUS — %s %s\n"
            "Mode: %s\n"
            "T=%d°C  H=%d%%  PH=%.1f\n"
            "Lux=%d  Soil=%d%%\n"
            "%s",
            g_date, g_time,
            g_autoMode ? "AUTO" : "MANUAL",
            g_tempC, g_hum, g_ph,
            g_lux, g_moist,
            relaysStateString().c_str()
          );
          Telegram_Enqueue(buf);
          continue;
        }

        if (low.startsWith("/mode")) {
          int sp = low.indexOf(' ');
          if (sp > 0) {
            String arg = low.substring(sp + 1); arg.trim();
            if (arg == "auto")   g_autoMode = true;
            else if (arg == "manual") g_autoMode = false;
            else { Telegram_Enqueue("📌 Usage: /mode auto | /mode manual"); continue; }

            LCD_ForceRefresh();  // cập nhật LCD ngay
            Telegram_Enqueue(String("✅ Mode → ") + (g_autoMode ? "AUTO" : "MANUAL"));
          } else {
            Telegram_Enqueue("📌 Usage: /mode auto | /mode manual");
          }
          continue;
        }

        if (low.startsWith("/relay")) {
          // /relay <fan|light|pump|pump2> <on|off>
          int s1 = low.indexOf(' ');
          int s2 = low.indexOf(' ', s1 + 1);
          if (s1 < 0 || s2 < 0) { Telegram_Enqueue("📌 Usage: /relay <fan|light|pump|pump2> <on|off>"); continue; }

          String name = low.substring(s1 + 1, s2); name.trim();
          String act  = low.substring(s2 + 1);     act.trim();
          int idx = relayNameToIndex(name);
          if (idx == 0) { Telegram_Enqueue("❌ Relay name invalid"); continue; }

          // Nếu muốn chỉ cho MANUAL điều khiển thì để nguyên:
          if (g_autoMode) { Telegram_Enqueue("🛑 AUTO mode. /mode manual để điều khiển tay."); continue; }

          bool on;
          if (act == "on") on = true;
          else if (act == "off") on = false;
          else { Telegram_Enqueue("📌 Action must be on|off"); continue; }

          Relays_Set(idx, on);
          LCD_ForceRefresh();
          const char* nm = (idx==1)?"Fan":(idx==2)?"Light":(idx==3)?"Pump":"Pump2";
          Telegram_Enqueue(String("✅ ") + nm + (on ? " ON" : " OFF"));
          continue;
        }

        if (low == "/ping" || low == "ping") {
          IPAddress ip = WiFi.localIP();
          char buf[192];
          snprintf(buf, sizeof(buf),
            "✅ ONLINE\nTime: %s %s\nIP: %d.%d.%d.%d\nRSSI: %d dBm\nMode: %s",
            g_date, g_time, ip[0], ip[1], ip[2], ip[3], WiFi.RSSI(),
            g_autoMode ? "AUTO" : "MANUAL");
          Telegram_Enqueue(buf);
          continue;
        }

        if (low == "/reset" || low == "reset") {
          // NEW: chốt update_id hiện tại để sau boot không polling lại chính lệnh này
          if (s_prefsInit) s_prefs.putUInt("last_upd", s_bot->messages[i].update_id);
        
          Telegram_Enqueue("♻️ Restarting...");
          Telegram_MarkReboot("telegram");
          delay(200);
          ESP.restart();
          continue;
        }

        if (low.startsWith("/")) {
          Telegram_Enqueue("❓ Unknown command. /help");
        }
      }

      if (n > 0) {
        s_bot->last_message_received = s_bot->messages[n - 1].update_id;
        if (s_prefsInit) s_prefs.putUInt("last_upd", s_bot->last_message_received);  // <— NEW
      }
      
    }

    vTaskDelay(pdMS_TO_TICKS(200));
  }
}
