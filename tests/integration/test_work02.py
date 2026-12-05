"""作品02（io0323/iot-modular-node-esp32）のホスト版を相手にした結合テストと、BOOT の platform_reason の受け流し。

作品02 v0.1.2 は共通仕様 v0.2.5 の電文を送る（BOOT の detail.platform_reason は "HOST"、
mcu-cpp-01 の7チャネル）。state で自動登録され、強制終了（LWT）で offline になり DEVICE_OFFLINE が出る。
MCU_CPP_01_BIN に作品02 のホスト版の実行ファイルを指定する（make integration が用意する）。

platform_reason（v0.2.5 #52）は診断用の任意の項目：検証で通し、履歴の events.payload にそのまま残す。
"""

from __future__ import annotations

import asyncio
import json
import os
import subprocess
from pathlib import Path
from typing import Any

import pytest

from iotspec.clock import SystemClock, format_ts
from iotspec.ids import new_ulid
from iotspec.sim.mqtt import BrokerAddress, client_for

from .conftest import ROOT, Gateway, device_events, observing

pytestmark = pytest.mark.asyncio

_CHANNELS_V025 = {"temp_air", "humidity", "pressure", "lux", "soil", "temp_aux", "humidity_aux"}


def _boot_rows(gateway: Gateway) -> list[tuple[str, dict[str, Any]]]:
    """履歴の events の mcu-cpp-01 の BOOT（msg_id と、電文の payload を JSON にした payload 列）。"""
    rows = gateway.history(
        "SELECT msg_id, payload FROM events WHERE device_id = 'mcu-cpp-01' AND code = 'BOOT' ORDER BY ts"
    )
    return [(r[0], json.loads(r[1])) for r in rows]


async def test_work02_host_is_registered_and_goes_offline_on_kill(
    broker: BrokerAddress, gateway: Gateway, tmp_path: Path
) -> None:
    binary = os.environ.get("MCU_CPP_01_BIN")
    if not binary:
        pytest.fail("MCU_CPP_01_BIN（作品02 のホスト版）が指定されていない")
    async with observing(broker) as seen:
        log = (tmp_path / "work02.log").open("w", encoding="utf-8")
        device = subprocess.Popen(
            [binary, "--broker", f"{broker.host}:{broker.port}"], stdout=log, stderr=subprocess.STDOUT
        )
        try:
            assert await asyncio.to_thread(
                gateway.wait_for_log, r"event=device_registered device=mcu-cpp-01", 15
            ), gateway.log()
            assert await asyncio.to_thread(
                gateway.wait_for_log, r"event=device_status device=mcu-cpp-01 from=\w+ to=online", 15
            ), gateway.log()
            await asyncio.sleep(5)  # telemetry をいくつか受ける
            # v0.2.5 #53：temp_aux・humidity_aux を含む7チャネルで登録される
            devices = await asyncio.to_thread(gateway.gwctl, "devices")
            cpp = next(d for d in devices["result"] if d["device_id"] == "mcu-cpp-01")
            assert {c["channel"] for c in cpp["channels"]} == _CHANNELS_V025, cpp
        finally:
            device.kill()  # 強制終了：ブローカーが LWT を発行する
            device.wait()
            log.close()
        assert await asyncio.to_thread(
            gateway.wait_for_log, r"event=device_status device=mcu-cpp-01 from=\w+ to=offline", 15
        ), gateway.log()
        await asyncio.sleep(0.5)
    assert len(device_events(seen, "DEVICE_OFFLINE", "mcu-cpp-01")) == 1
    stats = gateway.stop()
    assert stats["device_mcu-cpp-01"] == "offline"
    # 作品02 の電文（v0.2.5）はすべて v0.2.5 の Schema に適合する
    assert not [k for k in stats if k.startswith("rejected_")], stats
    assert int(stats["mqtt_accepted"]) > 3
    # BOOT の platform_reason（#52）は履歴の events.payload にそのまま残る
    boots = _boot_rows(gateway)
    assert boots, gateway.log()
    assert boots[0][1]["detail"]["platform_reason"] == "HOST", boots


async def test_boot_with_platform_reason_is_accepted_and_kept_in_history(
    broker: BrokerAddress, gateway: Gateway
) -> None:
    """samples/valid/event__boot_platform_reason.json と同じ形の BOOT を mcu-cpp-01 名義で直接発行する
    （mcu_cpp_01 の代役は platform_reason を送らないため）。"""
    sample_path = ROOT / ".iotspec" / os.environ.get("IOTSPEC_REF", "v0.2.5") / "samples" / "valid"
    boot = json.loads((sample_path / "event__boot_platform_reason.json").read_text(encoding="utf-8"))
    clock = SystemClock()
    boot.update(msg_id=new_ulid(clock), ts=format_ts(clock.now()))
    async with client_for(broker, "mcu-cpp-01", unique=True) as client:
        await client.publish("iot/v1/home/mcu-cpp-01/event", json.dumps(boot).encode(), qos=1)
    assert await asyncio.to_thread(
        gateway.wait_for_log, rf"event=mqtt_in .*msg_id={boot['msg_id']}", 10
    ), gateway.log()
    stats = gateway.stop()  # 履歴を書き切って終わる
    assert not [k for k in stats if k.startswith("rejected_")], stats
    boots = _boot_rows(gateway)
    assert [b[0] for b in boots] == [boot["msg_id"]], boots
    assert boots[0][1]["detail"] == {
        "reset_reason": "power_on",
        "platform_reason": "ESP_RST_POWERON",
    }
