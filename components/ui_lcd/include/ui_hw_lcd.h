/*
 * ui_hw_lcd — адаптер: екрани FocusDesk на дисплеї ST7789 (драйвер components/display, A).
 *
 * Рендер екранів (components/screens) віддає до 4 рядків тексту; цей адаптер
 * малює їх драйвером A. Перемальовуються лише рядки, що змінились, тому екран
 * не мерехтить при оновленні кожну секунду.
 *
 * Розкладка 240x240: чотири смуги по 60 пікселів. Звичайний рядок — шрифт 8x16
 * (до 30 символів), рядок DISP_STYLE_BIG — шрифт 16x32 (до 15 символів),
 * DISP_STYLE_INVERT — чорний текст на помаранчевому тлі.
 */
#ifndef UI_HW_LCD_H
#define UI_HW_LCD_H

#include <stdbool.h>
#include "ui_hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Ініціалізує дисплей і підміняє hw->display на LCD-версію.
 * true — дисплей готовий; false — hw лишається як було (лог), працюємо без екрана. */
bool ui_hw_lcd_init(ui_hw_t *hw);

#ifdef __cplusplus
}
#endif
#endif
