#pragma once
#if defined(ESP_PLATFORM)
#include "sdkconfig.h"
#endif
#ifdef CONFIG_DC_UI_ENGLISH
#define DC_TEXT(zh, en) en
#define DC_IS_ENGLISH 1
#else
#define DC_TEXT(zh, en) zh
#define DC_IS_ENGLISH 0
#endif
