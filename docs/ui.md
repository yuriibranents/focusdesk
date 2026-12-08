# UI: екрани і кнопки

Повна таблиця керування: `docs/state_machines.md`, розділ 6.

Запуск без плати (з MSYS2, з кореня репозиторію):

    gcc -std=c11 -Wall -Wextra -Werror -Icomponents/focusdesk_common/include -Icomponents/screens/include -Icomponents/ui/include -Icomponents/focus_session/include -Icomponents/task_scheduler/include -Icomponents/arbiter/include test/host/ui_demo.c components/screens/screens.c components/screens/display_text.c components/ui/ui_core.c components/ui/ui_hw_log.c components/focus_session/focus_session.c components/task_scheduler/task_scheduler.c components/arbiter/arbiter.c -o ui_demo.exe
    ./ui_demo.exe

Показує всі екрани по черзі з реальними автоматами. Еталон: `test/host/ui_screens.expected`.
