# event_generator (B9)

Сценарій «у секунду t зроби дію» без датчика й кнопок. Чистий C, тести на ПК.

- `evg_init / evg_poll / evg_reset / evg_finished`: віддає кроки, що настали
- `evg_to_event`: BACK, LOST, START, SEEN, DONE -> event_t для q_events
- SELECT, CANCEL, SCHEDULE подіями не є (це виклики автоматів); їх виконує replay

Використання:
- `test/host/replay.c` (ПК): сценарій із файлу -> справжні автомати -> журнал
- прошивка з `FD_SIM_PRESENCE=1` і демо-кнопки `FD_SIM_DEMO=1`: масив кроків у `app_tasks.c`
