"""Phase 7 の結合テスト：gw-01 自身の BOOT（共通仕様 第6章の発行元「全て」・v0.2.5 #51）。

- MQTT につながると、gw-01 が state（online）を出したあとに BOOT を 1 回出す。どちらもスキーマに適合する
- 状態ディレクトリに前回の記録がなければ power_on（no_previous_record）
- 同じ状態ディレクトリで正常停止（SIGTERM）→ 起動し直すと software（clean_shutdown_marker）。boot_id は変わる
"""

from __future__ import annotations

import asyncio
import tempfile
from pathlib import Path
from typing import Any

import pytest

from iotspec.schema import validate
from iotspec.sim.mqtt import BrokerAddress

from .conftest import GatewayFactory, Observed, observing

pytestmark = pytest.mark.asyncio


def _gw_messages(seen: list[Observed]) -> list[dict[str, Any]]:
    """gw-01 自身の state と event（届いた順）。retain で残っていた古い state は除く。"""
    return [
        o.message
        for o in seen
        if o.message is not None
        and o.message.get("device_id") == "gw-01"
        and o.message.get("schema") in ("iot.v1.state", "iot.v1.event")
        and not o.retain
    ]


async def _boot_once(broker: BrokerAddress, gateway_factory: GatewayFactory, state_dir: Path) -> dict[str, Any]:
    """起動して state→BOOT の順を確かめ、正常停止する。BOOT の電文を返す。"""
    async with observing(broker, "iot/v1/home/gw-01/#") as seen:
        gw = await asyncio.to_thread(gateway_factory, "/nonexistent/uart", None, state_dir)
        assert await asyncio.to_thread(gw.wait_for_log, r"event=boot reset_reason="), gw.log()
        await asyncio.sleep(1.0)
    gw.stop()

    messages = _gw_messages(seen)
    for message in messages:
        assert validate(message) == [], message
    boots = [m for m in messages if m["schema"] == "iot.v1.event" and m["payload"]["code"] == "BOOT"]
    assert len(boots) == 1, messages
    states = [m for m in messages if m["schema"] == "iot.v1.state"]
    assert states and states[0]["payload"]["status"] == "online", messages
    assert messages.index(states[0]) < messages.index(boots[0]), "state（online）より先に BOOT が出た"
    boot = boots[0]
    assert boot["boot_id"] == states[0]["boot_id"]
    assert boot["payload"]["severity"] == "info"
    return boot


async def test_gw_publishes_state_then_boot_with_reset_reason(
    broker: BrokerAddress, gateway_factory: GatewayFactory
) -> None:
    state_dir = Path(tempfile.mkdtemp(prefix="gwboot-", dir="/tmp"))

    first = await _boot_once(broker, gateway_factory, state_dir)
    assert first["payload"]["detail"] == {
        "reset_reason": "power_on",
        "platform_reason": "no_previous_record",
    }, first

    second = await _boot_once(broker, gateway_factory, state_dir)
    assert second["payload"]["detail"] == {
        "reset_reason": "software",
        "platform_reason": "clean_shutdown_marker",
    }, second
    assert second["boot_id"] != first["boot_id"]
