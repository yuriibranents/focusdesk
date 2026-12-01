"""Точка входу бота: python -m bot.main (запускати з кореня репозиторію)."""

import asyncio
import logging
import os

from aiogram import Bot, Dispatcher
from dotenv import load_dotenv

from .db import Database
from .handlers import build_router
from .mqtt_client import MqttBridge, MqttConfig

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
        raise SystemExit("ALLOWED_CHAT_ID має бути числом (id вашого чату з ботом).")
    device_id = _require_env("DEVICE_ID")

    db = Database(os.environ.get("DB_PATH", "focusdesk.db"))

    bridge = MqttBridge(MqttConfig.from_env())
    await bridge.start()

    async def publish(schedule: dict) -> None:
        await bridge.publish_schedule(device_id, schedule)
        if not bridge.connected:
            raise RuntimeError("Немає зв'язку з брокером: розклад у черзі, дійде після перепідключення")

    dp = Dispatcher()
    dp.include_router(build_router(db, publish, chat_id))
    bot = Bot(token=token)
    log.info("Бот запущено")
    try:
        await dp.start_polling(bot)
    finally:
        await bridge.stop()


if __name__ == "__main__":
    logging.basicConfig(level=logging.INFO)
    asyncio.run(main())
