#pragma once
#define xTaskGetTickCount()  fakeTick
#define pdMS_TO_TICKS(ms)    (ms)
#define configTICK_RATE_HZ   1000u
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL()  ((void)0)
