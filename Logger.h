#ifndef LOGGER_H
#define LOGGER_H

#include <Arduino.h>
#include <RTClib.h>

// ---- Externs từ main / các lib khác ----
extern RTC_DS3231 rtc;
extern void RTC_BuildStrings(DateTime now, String &dateStr, String &timeStr, String &isoStr);

extern int  g_tempC, g_hum, g_pres, g_lux, g_moist;
extern float g_ph;
extern bool r1, r2, r3, r4;


extern const char* SHEETS_URL;
extern const char* SHEETS_SECRET;

extern bool connectWiFiWithTimeout(uint32_t timeout_ms);
extern void powerOffWiFi();

extern const uint32_t LOG_PERIOD_MS;

bool Logger_PostSnapshot();
bool Logger_PostEvent(const String& event, const String& relay, const String& state);
void Logger_InitQueue();
bool Logger_EnqueueEvent(const char* event, const char* relay, const char* state);

void TaskLogger(void *pvParameters);

#endif // LOGGER_H
