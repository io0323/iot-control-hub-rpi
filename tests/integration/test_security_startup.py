"""NFR-06（設定の誤りは起動時に検出して理由を出して終了）と NFR-07（作品04 は cmd を発行できない）。

NFR-07 の ACL は iot-common-spec の deploy/mosquitto のもの（結合テストのブローカーがそのまま使う）。
"""

from __future__ import annotations

import asyncio
import os
import subprocess
import time
from pathlib import Path

import pytest

from iotspec.sim.mqtt import BrokerAddress, client_for

pytestmark = pytest.mark.asyncio

_CMD = "iot/v1/home/mcu-cpp-01/cmd"
_REQUEST = "iot/v1/home/app-01/request"


async def test_app_01_cannot_publish_cmd_but_can_publish_request(broker: BrokerAddress) -> None:
    received: list[str] = []
    async with client_for(broker, "observer", unique=True) as observer:
        await observer.subscribe(_CMD, qos=1)
        await observer.subscribe(_REQUEST, qos=1)

        async def collect() -> None:
            async for message in observer.messages:
                received.append(str(message.topic))

        task = asyncio.create_task(collect())
        async with client_for(broker, "app-01", unique=True) as app:
            await app.publish(_CMD, b'{"forged": true}', qos=1)  # ACL で捨てられる
            await app.publish(_REQUEST, b'{"probe": true}', qos=1)  # 許される（対照）
        await asyncio.sleep(2)
        task.cancel()
    assert _REQUEST in received, "対照の request が届かない（ブローカーの設定を確かめる）"
    assert _CMD not in received, "app-01 の cmd がブローカーを通った"


def test_config_error_exits_with_code_2_and_reason(tmp_path: Path) -> None:
    config = tmp_path / "gateway.yaml"
    config.write_text("site: home\nmqtt:\n  port: not-a-number\nqueues:\n  inbound: -1\n", encoding="utf-8")
    started = time.monotonic()
    done = subprocess.run(
        [os.environ["GW_BIN"], "--config", str(config)],
        capture_output=True,
        text=True,
        timeout=10,
        check=False,
    )
    assert done.returncode == 2, done.stderr
    assert time.monotonic() - started < 3
    output = done.stdout + done.stderr
    assert "port" in output and "inbound" in output, output
