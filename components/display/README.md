# display (C2)

Інтерфейс екрана і рендер усіх екранів FocusDesk.

- `display.h`: `display_ops_t` (begin / line / end) — єдине, що має реалізувати
  драйвер дисплея (A, C1). Екран — `DISP_ROWS`=4 рядки по `DISP_COLS`=20 **символів**
  (UTF-8, кирилиця), стиль рядка: NORMAL / BIG (час) / INVERT (увага).
- `screens.c`: `screen_render()` — з `ui_cmd_t` від арбітра збирає рядки для 8 екранів
  (IDLE, GOAL_LIST, FOCUS, банер «Готово», FOCUS_PAUSED, BREAK, TASK, ERROR, ABSENCE_ALERT).
  Не залежить від заліза.
- `display_text.c`: текстовий бекенд (рамка в лозі / терміналі). Працює без дисплея.

## Підключення справжнього дисплея
Написати 3 функції й заповнити `display_ops_t`:
`begin` очищає буфер кадру, `line(row, utf8, style)` малює рядок, `end` виводить кадр.
Шрифт має містити кирилицю. `ui_hw_t.display` у `ui_task` замінити на свій.
