# screens (C2)

Рендер усіх екранів FocusDesk (текст, розкладка). Сам драйвер ST7789 (C1, A) лежить у `components/display`; цей компонент не залежить від нього й працює без заліза.

- `screens.h`: `display_ops_t` (begin / line / end) — єдине, що має реалізувати
  драйвер дисплея (A, C1). Екран — `DISP_ROWS`=4 рядки по `DISP_COLS`=20 **символів**
  (UTF-8, кирилиця), стиль рядка: NORMAL / BIG (час) / INVERT (увага).
- `screens.c`: `screen_render()` — з `ui_cmd_t` від арбітра збирає рядки для 8 екранів
  (IDLE, GOAL_LIST, FOCUS, банер «Готово», FOCUS_PAUSED, BREAK, TASK, ERROR, ABSENCE_ALERT).
  Не залежить від заліза.
- `display_text.c`: текстовий бекенд (рамка в лозі / терміналі). Працює без дисплея.

## Підключення справжнього дисплея (адаптер до components/display)
Написати 3 функції й заповнити `display_ops_t`:
`begin` очищає буфер кадру, `line(row, utf8, style)` малює рядок, `end` виводить кадр.
Шрифт має містити кирилицю (він уже є в драйвері A). Адаптер: `begin` = `display_fill(COLOR_BLACK)`, `line` = `display_draw_text_centered`/`display_draw_text` за стилем (BIG = `DISPLAY_FONT_BIG`, INVERT = світлий фон), `end` нічого. `ui_hw_t.display` у `ui_task` замінити на адаптер.
