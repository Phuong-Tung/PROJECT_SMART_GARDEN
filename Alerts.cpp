#include <Arduino.h>
#include <stdarg.h>

// ==== externs ====
extern int  g_tempC, g_hum, g_pres, g_lux, g_moist;
extern char g_date[11], g_time[9];
extern bool g_autoMode;
extern bool r1, r2, r3, r4;

struct AutoThresholds {
  int DAY_START, DAY_END, LIGHT_DAY_START, LIGHT_DAY_END;
  int T_ON_DAY, T_ON_NIGHT, LUX_OK, SOIL_ON, SOIL_OFF;
};
extern AutoThresholds thr;

extern bool Telegram_Enqueue(const char* msg);

// ===== Mirror MODE/RELAY =====
static inline const char* relayName(int idx){
  switch(idx){ case 1:return "Fan"; case 2:return "Light"; case 3:return "Pump"; case 4:return "Pump2"; default:return "?"; }
}
static void fmtStamp(char* out, size_t n){
  if (g_time[2]==':' && g_time[5]==':') snprintf(out,n,"%s %s",g_date,g_time);
  else snprintf(out,n,"N/A");
}
static void sendModeAndRelayDeltaOnce(bool oldAuto, bool newAuto, bool oldR[4], bool newR[4]){
  char stamp[32]; fmtStamp(stamp,sizeof(stamp));
  char line[220]; line[0]='\0'; bool any=false;
  for(int i=0;i<4;i++) if(oldR[i]!=newR[i]){ any=true; char seg[42];
    snprintf(seg,sizeof(seg),"%s %s→%s  ",relayName(i+1),oldR[i]?"ON":"OFF",newR[i]?"ON":"OFF");
    strncat(line,seg,sizeof(line)-strlen(line)-1);
  }
  char msg[360];
  if(any) snprintf(msg,sizeof(msg),"⚙️ MODE: %s → %s @ %s\n🔁 Relays: %s",
                   oldAuto?"AUTO":"MANUAL", newAuto?"AUTO":"MANUAL", stamp, line);
  else    snprintf(msg,sizeof(msg),"⚙️ MODE: %s → %s @ %s\n🔁 Relays: (no change)",
                   oldAuto?"AUTO":"MANUAL", newAuto?"AUTO":"MANUAL", stamp);
  Telegram_Enqueue(msg);
}
static bool firstRun=true; static bool lastAuto=false; static bool lastR[4]={0,0,0,0};

// ===== Alert state & per-type timers =====
static bool warnTemp=false, warnSoil=false, warnLux=false;
static uint32_t lastTempMs=0, lastSoilMs=0, lastLuxMs=0;
static const uint32_t REPEAT_MS = 300000; // 5 phút

static inline void sendLine(const char* fmt, ...){
  char m[240]; va_list ap; va_start(ap,fmt); vsnprintf(m,sizeof(m),fmt,ap); va_end(ap);
  if (Telegram_Enqueue(m)) vTaskDelay(pdMS_TO_TICKS(60));
}

void TaskAlerts(void *pv){
  (void)pv;
  vTaskDelay(pdMS_TO_TICKS(5000)); // cho hệ thống ổn định

  for(;;){
    // ===== Mirror MODE/RELAY =====
    if (firstRun){
      lastAuto=g_autoMode; lastR[0]=r1; lastR[1]=r2; lastR[2]=r3; lastR[3]=r4; firstRun=false;
    } else {
      bool nowAuto=g_autoMode; bool nowR[4]={r1,r2,r3,r4};
      if(nowAuto!=lastAuto){
        vTaskDelay(pdMS_TO_TICKS(300)); // cho auto settle
        nowR[0]=r1; nowR[1]=r2; nowR[2]=r3; nowR[3]=r4;
        sendModeAndRelayDeltaOnce(lastAuto,nowAuto,lastR,nowR);
        lastAuto=nowAuto; for(int i=0;i<4;i++) lastR[i]=nowR[i];
        vTaskDelay(pdMS_TO_TICKS(60));
      } else {
        bool changed = (nowR[0]!=lastR[0])||(nowR[1]!=lastR[1])||(nowR[2]!=lastR[2])||(nowR[3]!=lastR[3]);
        if(changed){
          char stamp[32]; fmtStamp(stamp,sizeof(stamp));
          char line[220]; line[0]='\0';
          for(int i=0;i<4;i++) if(nowR[i]!=lastR[i]){ char seg[42];
            snprintf(seg,sizeof(seg),"%s %s→%s  ",relayName(i+1),lastR[i]?"ON":"OFF",nowR[i]?"ON":"OFF");
            strncat(line,seg,sizeof(line)-strlen(line)-1);
          }
          char msg[320]; snprintf(msg,sizeof(msg),"🔧 Relay change @ %s\n%s",stamp,line);
          Telegram_Enqueue(msg);
          for(int i=0;i<4;i++) lastR[i]=nowR[i];
          vTaskDelay(pdMS_TO_TICKS(60));
        }
      }
    }

    // ===== Alerts: KHÔNG phụ thuộc giờ hợp lệ; Lux 24/7 =====
    bool timeValid = (g_time[2]==':' && g_time[5]==':');
    int  hour      = timeValid ? ( (g_time[0]-'0')*10 + (g_time[1]-'0') ) : 12;
    bool isDay     = timeValid ? (hour>=thr.DAY_START && hour<thr.DAY_END) : true;

    const bool LIGHT_ANYTIME = true;
    bool lightWindow = LIGHT_ANYTIME ? true
                                     : (hour>=thr.LIGHT_DAY_START && hour<thr.LIGHT_DAY_END);

    char stamp[32]; fmtStamp(stamp,sizeof(stamp));
    uint32_t now = millis();

    // --- Temperature ---
    int Tthr = isDay ? thr.T_ON_DAY : thr.T_ON_NIGHT;
    if (g_tempC >= Tthr){
      if (!warnTemp){ sendLine("[ALERT]%s Temp HIGH: %d°C (>= %d) at %s",
           g_autoMode?"[AUTO]":"[MANUAL]", g_tempC, Tthr, stamp);
           warnTemp=true; lastTempMs=now;
      } else if (now - lastTempMs >= REPEAT_MS){
        sendLine("[ALERT]%s Temp still HIGH: %d°C (>= %d) at %s",
           g_autoMode?"[AUTO]":"[MANUAL]", g_tempC, Tthr, stamp);
        lastTempMs=now;
      }
    } else if (warnTemp && g_tempC <= Tthr - 2){
      sendLine("[OK]%s Temp back to normal: %d°C at %s",
         g_autoMode?"[AUTO]":"[MANUAL]", g_tempC, stamp);
      warnTemp=false; lastTempMs=0;
    }

    // --- Soil moisture ---
    if (g_moist <= thr.SOIL_ON){
      if (!warnSoil){ sendLine("[ALERT]%s Soil moisture LOW: %d%% (<= %d) at %s",
            g_autoMode?"[AUTO]":"[MANUAL]", g_moist, thr.SOIL_ON, stamp);
            warnSoil=true; lastSoilMs=now;
      } else if (now - lastSoilMs >= REPEAT_MS){
        sendLine("[ALERT]%s Soil moisture still LOW: %d%% (<= %d) at %s",
            g_autoMode?"[AUTO]":"[MANUAL]", g_moist, thr.SOIL_ON, stamp);
        lastSoilMs=now;
      }
    } else if (warnSoil && g_moist >= thr.SOIL_ON + 5){
      sendLine("[OK]%s Soil restored: %d%% at %s",
          g_autoMode?"[AUTO]":"[MANUAL]", g_moist, stamp);
      warnSoil=false; lastSoilMs=0;
    }

    // --- Lux (24/7; báo THIẾU SÁNG: < LUX_OK) ---
    if (lightWindow){
      if (g_lux < thr.LUX_OK){
        if (!warnLux){ sendLine("[ALERT]%s Lux LOW: %d lx (< %d) at %s",
              g_autoMode?"[AUTO]":"[MANUAL]", g_lux, thr.LUX_OK, stamp);
              warnLux=true; lastLuxMs=now;
        } else if (now - lastLuxMs >= REPEAT_MS){
          sendLine("[ALERT]%s Lux still LOW: %d lx (< %d) at %s",
              g_autoMode?"[AUTO]":"[MANUAL]", g_lux, thr.LUX_OK, stamp);
          lastLuxMs=now;
        }
      } else if (warnLux && g_lux >= thr.LUX_OK + 200){
        sendLine("[OK]%s Lux sufficient: %d lx at %s",
            g_autoMode?"[AUTO]":"[MANUAL]", g_lux, stamp);
        warnLux=false; lastLuxMs=0;
      }
    }

    vTaskDelay(pdMS_TO_TICKS(300));
  }
}
