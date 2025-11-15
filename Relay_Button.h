#ifndef RELAY_BUTTON_H
#define RELAY_BUTTON_H
#include <Arduino.h>


// Pins & relay levels are now defined as const int in your .ino
// so we declare them here as extern to link across translation units.
extern const int RELAY1;
extern const int RELAY2;
extern const int RELAY3;
extern const int RELAY4;
extern const int RELAY_ON;
extern const int RELAY_OFF;


extern const int BTN1;
extern const int BTN2;
extern const int BTN3;
extern const int BTN4;
extern const int BTN_MODE;
extern const int BTN_UI; // <--- NEW: UI toggle button


// Nút kiểu ACTIVE_LOW (nhấn = LOW) với INPUT_PULLUP
#ifndef BTN_ACTIVE_LOW
#define BTN_ACTIVE_LOW true
#endif


extern volatile bool g_autoMode; // true = AUTO, false = MANUAL
extern bool r1, r2, r3, r4;


void RB_Init(); // gọi 1 lần ở setup()
void RB_Task(); // gọi liên tục trong loop() (MODE + Manual + UI)
void RB_TaskManual(); // chỉ xử lý Manual (giữ để tương thích)
void RB_SetAuto(bool on);
bool RB_IsManual();


void RB_SetRelay1(bool on);
void RB_SetRelay2(bool on);
void RB_SetRelay3(bool on);
void RB_SetRelay4(bool on);


void RB_ToggleRelay1();
void RB_ToggleRelay2();
void RB_ToggleRelay3();
void RB_ToggleRelay4();

// ===== Seasons API =====
enum Season { SPRING=0, SUMMER=1, AUTUMN=2, WINTER=3 };

struct SeasonProfile {
  int soil_on;  // %  turn pump ON when moisture < soil_on
  int soil_off; // %  turn pump OFF when moisture > soil_off (hysteresis)
  int temp_on;  // °C turn fan ON when temp > temp_on
  int temp_off; // °C turn fan OFF when temp < temp_off
  int lux_on;   // lx  turn light ON when lux < lux_on
  int lux_off;  // lx  turn light OFF when lux > lux_off
};

// Optional: override default season thresholds at runtime
void RB_SetSeasonProfiles(const SeasonProfile profiles[4]);
#endif
