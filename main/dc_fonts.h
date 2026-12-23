// dc_fonts.h —— 字体分配。
//
// 官方 sdkconfig 只开了 Montserrat 14/20:没有汉字,也没有音标符号。
// 数据层已生成子集字库 data/lv_font_vocab_16.c(16px 4bpp,词库全部
// 汉字+IPA+ASCII+UI 常用字,见 data/FORMAT.md),所以:
//   汉字/音标/UI 文字 -> lv_font_vocab_16(line_height 20)
//   英文单词大字      -> Montserrat 28(纯 ASCII;需在 sdkconfig 追加
//                        CONFIG_LV_FONT_MONTSERRAT_28=y,见片段文件)
//   长单词(>14 字符) -> Montserrat 20(官方已开)
//
// ★ UI 里新加汉字前先查 data/charset.txt:不在字库里会显示空白/方框。
// 本应用现有 UI 汉字已逐字核对过(2026-12-21,全在字库内;注意"这"
// 不在字库里,所以文案用"本轮"不用"这一轮")。
// 对勾/小猫/撒花一律用对象和线条画,不依赖 LV_SYMBOL_*。
#pragma once

#include "lvgl.h"

LV_FONT_DECLARE(lv_font_vocab_16);

#define DC_FONT_WORD       (&lv_font_montserrat_28)
#define DC_FONT_WORD_SMALL (&lv_font_montserrat_20)
#define DC_FONT_IPA        (&lv_font_vocab_16)
#define DC_FONT_CJK        (&lv_font_vocab_16)

#include "dc_i18n.h"
#if DC_IS_ENGLISH
#define DC_FONT_UI (&lv_font_montserrat_14)
#else
#define DC_FONT_UI DC_FONT_CJK
#endif
