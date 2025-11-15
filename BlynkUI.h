#ifndef BLYNK_UI_H
#define BLYNK_UI_H

#include <Arduino.h>

// ĐẢM BẢO CÓ TEMPLATE MACROS TRƯỚC KHI include <BlynkSimpleEsp32.h> trong .cpp
#ifndef BLYNK_TEMPLATE_ID
  #define BLYNK_TEMPLATE_ID   "TMPL6pxWFny2y"
#endif
#ifndef BLYNK_TEMPLATE_NAME
  #define BLYNK_TEMPLATE_NAME "SmartFarm"
#endif
// LƯU Ý: Token ta truyền runtime qua BlynkUI_Init(), không bắt buộc define macro BLYNK_AUTH_TOKEN ở đây

// Khởi tạo Blynk (gọi trong setup)
void BlynkUI_Init(const char* auth, const char* host = nullptr, uint16_t port = 0);

// Chạy vòng lặp Blynk (gọi trong loop)
void BlynkUI_Run();

#endif // BLYNK_UI_H
