# replay: прогін сценаріїв на ПК

`replay` проганяє послідовність подій через **справжні** автомати (`sitting_monitor`,
`focus_session`, `task_scheduler`) і арбітр. Плата не потрібна. Порядок обробки такий
самий, як у Logic Task.

## Запуск (MSYS2, з кореня репозиторію)
```
gcc -std=c11 -Wall -Wextra -g -Icomponents/focusdesk_common/include -Icomponents/event_generator/include -Icomponents/sitting_monitor/include -Icomponents/focus_session/include -Icomponents/task_scheduler/include -Icomponents/arbiter/include test/host/replay.c components/event_generator/event_generator.c components/sitting_monitor/sitting_monitor.c components/focus_session/focus_session.c components/task_scheduler/task_scheduler.c components/arbiter/arbiter.c -o replay.exe
./replay.exe test/host/scenarios/focus_session.txt
```
Параметри: `--csv` (таблиця для аналізу, F14), `--ui-all` (усі оновлення екрана, зокрема
щосекундний відлік), `--check очікуване.txt` (порівняти з еталоном, код виходу 1 при розбіжності).

## Формат сценарію
```
# коментар
config sit_threshold_min 6        # будь-яке поле config_t із списку нижче
goal 1 25 Deep work               # id, хвилини, назва (ціль для розкладу)
task 1 90 Call dentist            # id, секунда настання, текст
end 4400                          # тривалість, секунди
0    schedule 1                   # прийняти розклад (версія 1) з goal/task вище
1    back                         # людина з'явилась (PRESENCE_BACK)
2    select 1                     # вибір цілі енкодером
3    start                        # кнопка «старт»
60   lost                         # PRESENCE_LOST
100  seen        або  seen 1      # «бачу» (id необов'язковий)
130  done 1                       # «виконано»
200  cancel                       # скасувати сесію
```
Поля config: `sit_threshold_min`, `break_reset_min`, `absence_alert_min`,
`presence_lost_debounce_s`, `presence_back_debounce_s`, `suspend_after_min`, `task_repeat_s`.

Час: початок сценарію = 0, UTC-час задач = 1800000000 + секунда. Тік 1 с; на секунді t
спершу виконується тік, що приводить до t, потім кроки t (у порядку файлу).

## Вивід
```
t=3720 EVENT BREAK_DUE id=0 value=60 text=""
t=3720 UI    screen=BREAK ring=PULSE rgb=255,160,0 rv=0 sound=BEEP_SHORT value=0 text="Час на перерву"
```
`IN` вхідна дія, `EVENT` вихідна подія автомата, `UI` команда арбітра для екрана, кільця й
зумера, `REJECTED` відхилена дія. UI-рядок друкується при зміні екрана, кільця, кольору,
тексту або звуку. В кінці `END ...` із підсумковим станом.

## Сценарії (test/host/scenarios)
| Файл | Що перевіряє |
|---|---|
| sitting_break | коротка відсутність не скидає сидіння; BREAK_DUE один раз; BREAK_DONE за 10 хв |
| focus_session | пауза, відновлення, завершення, SUSPENDED і відновлення кнопкою |
| task_during_break | задача перекриває перерву, після «бачу» вертається BREAK |
| return_after_break | BREAK_DONE, «Повернись» через 20 хв, знімається поверненням |
| session_and_task | сесія й задача одночасно (E9) |
| break_at_session_end | перерва в момент завершення сесії (E9) |

Новий сценарій: написати `.txt`, прогнати, **перевірити результат очима**, зберегти
вивід як `.expected` (`replay x.txt > x.expected`) і додати ім'я в цикл у `test/host/CMakeLists.txt`.
CI порівнює вивід з еталоном; еталон це зафіксована й перевірена поведінка.

## Що помітили під час прогонів
- Банер «сесію завершено» (10 с) у реальному порядку обробки видно ~9 с: тік того ж
  моменту вже зменшує лічильник.
- Якщо сесія завершилась під червоним кільцем задачі, а «бачу» натиснули пізніше за
  банер, звук завершення не лунає: банер лічиться, навіть коли прихований.
