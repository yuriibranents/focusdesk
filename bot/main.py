"""Точка входу бота: python -m bot.main."""

import asyncio
import logging
import os
from datetime import datetime, timezone

from aiogram import Bot, Dispatcher
from dotenv import load_dotenv

from .db import Database
from .handlers import build_router
from .mqtt_client import (
    MqttBridge,
    MqttConfig,
    DeviceEvent,
    format_event_message,
    to_utc_iso,
)

log = logging.getLogger(__name__)


def _require_env(name: str) -> str:
    value = os.environ.get(name, "").strip()

    if not value:
        raise SystemExit(
            f"Не задано {name}. Скопіюйте .env.example у .env і заповніть."
        )

    return value


async def main() -> None:
    load_dotenv()

    token = _require_env("BOT_TOKEN")

    try:
        chat_id = int(_require_env("ALLOWED_CHAT_ID"))
    except ValueError:
        raise SystemExit("ALLOWED_CHAT_ID має бути числом.")

    device_id = _require_env("DEVICE_ID")

    db = Database(os.environ.get("DB_PATH", "focusdesk.db"))

    bot = Bot(token=token)
    bridge = MqttBridge(MqttConfig.from_env())

    # Обробник подій від пристрою
    async def handle_event(ev: DeviceEvent) -> None:

        # Ігноруємо події від інших пристроїв
        if ev.device_id != device_id:
            return

        # Виконання задачі
        if ev.type == "TASK_DONE":
            task_id = ev.data.get("task_id")

            if type(task_id) is not int:
                log.warning("Некоректний task_id: %s", task_id)
                return

            updated = db.mark_task_done(task_id)

            if not updated:
                log.info(
                    "Задача #%s вже виконана або відсутня",
                    task_id,
                )
                return

            log.info("Задачу #%s збережено як DONE", task_id)

        # Завершення фокус-сесії
        elif ev.type == "FOCUS_DONE":
            event = dict(ev.data)

            event["ts"] = to_utc_iso(ev.ts or datetime.now(timezone.utc))

            summary_id = db.add_session_summary(
                event,
                device_id=ev.device_id,
            )

            log.info("Фокус-сесію #%s збережено", summary_id)

        # Надсилання повідомлення в Telegram
        message = format_event_message(ev)

        if message:
            await bot.send_message(
                chat_id=chat_id,
                text=message,
            )

    # Реєстрація обробника MQTT-подій
    bridge.on_event(handle_event)

    # Запуск MQTT
    await bridge.start()

    # Публікація розкладу з очікуванням ACK
    async def publish(schedule: dict) -> bool:

        acknowledged = await bridge.publish_schedule(
            device_id,
            schedule,
            wait_ack=5.0,
        )

        # Перевірка підключення до брокера
        if not bridge.connected:
            raise RuntimeError(
                "Немає зв'язку з брокером: розклад у черзі, "
                "дійде після перепідключення"
            )

        # Пристрій підтвердив отримання розкладу
        if acknowledged is True:
            log.info(
                "Розклад v%s підтверджено пристроєм %s",
                schedule["schedule_version"],
                device_id,
            )
            return True

        # Підтвердження не надійшло
        log.warning(
            "Не отримано ACK для розкладу v%s",
            schedule["schedule_version"],
        )

        return False

    # Реєстрація команд Telegram
    dp = Dispatcher()
    dp.include_router(build_router(db, publish, chat_id))

    log.info("Бот запущено")

    # Запуск бота
    try:
        await dp.start_polling(bot)
    finally:
        await bridge.stop()


if __name__ == "__main__":
    logging.basicConfig(level=logging.INFO)
    asyncio.run(main())
