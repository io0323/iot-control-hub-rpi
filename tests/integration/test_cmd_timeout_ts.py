"""Phase 10 の結合テスト：cmd の期限と TIMED_OUT を同じ時刻から作る（結合テスト F2、v0.2.7 #60）。

応答しない mcu-cpp-01 の代役へ、再送を使い切る要求を繰り返し（既定 50 回）、全部の回で
- cmd の expires_at ＝ 最初の cmd の ts ＋10秒
- failed の request/ack の ts − 最初の cmd の ts ≥ 12.000秒（expires_at＋2秒）
を確かめる。3つのアクチュエーター（fan_main・led_grow・pump）に並行して出し、1回あたり約12秒。
回数は環境変数 F2_REPEAT で変えられる。
"""

from __future__ import annotations

import asyncio
import json
import os
import time
from collections.abc import Iterator
from datetime import UTC, datetime
from typing import Any

import pytest

from iotspec.clock import SystemClock, format_ts, parse_ts
from iotspec.ids import new_ulid
from iotspec.sim.mqtt import BrokerAddress, client_for

from .conftest import GatewayFactory, Observed, clear_retained, observing
from .test_rules_mode import _CPP, _envelope

pytestmark = pytest.mark.asyncio


@pytest.fixture(autouse=True)
def _clear_retained_states(broker: BrokerAddress) -> Iterator[None]:
    yield
    asyncio.run(clear_retained(broker, ("mcu-cpp-01", "app-01", "mcu-c-01")))

_REPEAT = int(os.environ.get("F2_REPEAT", "50"))
_ACTUATORS = ("fan_main", "led_grow", "pump")
_FINISH_WAIT_S = 20.0
_MARGIN_MS = 12_000  # 最初の送信＋12秒（expires_at＋2秒）


def _gw(seen: list[Observed], schema: str) -> list[dict[str, Any]]:
    return [
        o.message
        for o in seen
        if o.message is not None
        and o.message.get("schema") == schema
        and o.message.get("device_id") == "gw-01"
    ]


def _ms(ts: str) -> int:
    """エンベロープの ts（ms 精度）を epoch の ms にする。"""
    return round(parse_ts(ts).timestamp() * 1000)


async def test_timed_out_failed_ts_is_at_least_twelve_seconds_after_first_cmd(
    broker: BrokerAddress, gateway_factory: GatewayFactory
) -> None:
    gateway = await asyncio.to_thread(gateway_factory, "/nonexistent/uart")
    boot = f"{int(time.time()) & 0xFFFFFFFF:08x}"
    state = {
        "status": "online",
        "mode": "auto",
        "channels": [{"channel": "temp_air", "unit": "degC", "period_ms": 1000}],
        "actuators": [
            {"id": a, "min": 0, "max": 1000, "max_on_s": None} for a in _ACTUATORS
        ],
        "fw_version": "0.0.1",
    }
    request_ids: list[str] = []
    async with (
        observing(broker) as seen,
        client_for(broker, _CPP, unique=True) as dev,
        client_for(broker, "app-01", unique=True) as app,
    ):
        await dev.publish(
            f"iot/v1/home/{_CPP}/state", _envelope("iot.v1.state", _CPP, 0, boot, state), qos=1
        )
        assert await asyncio.to_thread(
            gateway.wait_for_log, r"event=device_status device=mcu-cpp-01 from=\S+ to=online"
        ), gateway.log()
        seq = 0

        async def request(actuator: str) -> str:
            nonlocal seq
            seq += 1
            request_id = new_ulid(SystemClock())
            payload = {
                "request_id": request_id,
                "kind": "manual",
                "target": _CPP,
                "op": "set_actuator",
                "args": {"id": actuator, "level": 100 + seq},
            }
            message = {
                "schema": "iot.v1.request",
                "msg_id": new_ulid(SystemClock()),
                "device_id": "app-01",
                "seq": seq,
                "boot_id": "0000f202",
                "ts": format_ts(datetime.now(UTC)),
                "ts_source": "device",
                "payload": payload,
            }
            await app.publish("iot/v1/home/app-01/request", json.dumps(message), qos=1)
            return request_id

        def finished(request_id: str) -> bool:
            return any(
                m["payload"]["request_id"] == request_id and m["payload"]["status"] != "accepted"
                for m in _gw(seen, "iot.v1.request_ack")
            )

        async def worker(actuator: str, rounds: int) -> None:
            for _ in range(rounds):
                request_id = await request(actuator)
                request_ids.append(request_id)
                deadline = time.monotonic() + _FINISH_WAIT_S
                while not finished(request_id):
                    assert time.monotonic() < deadline, (request_id, gateway.log()[-3000:])
                    await asyncio.sleep(0.1)

        per = [
            _REPEAT // len(_ACTUATORS) + (1 if i < _REPEAT % len(_ACTUATORS) else 0)
            for i in range(len(_ACTUATORS))
        ]
        await asyncio.gather(*(worker(a, n) for a, n in zip(_ACTUATORS, per, strict=True)))
    gateway.stop()

    acks = _gw(seen, "iot.v1.request_ack")
    first_cmd: dict[str, dict[str, Any]] = {}
    for m in _gw(seen, "iot.v1.cmd"):
        first_cmd.setdefault(m["payload"]["cmd_id"], m)
    elapsed: list[int] = []
    for request_id in request_ids:
        mine = [m for m in acks if m["payload"]["request_id"] == request_id]
        failed = [m for m in mine if m["payload"]["status"] == "failed"]
        assert len(failed) == 1, mine
        assert failed[0]["payload"]["reason"] == "target_offline", failed
        cmd = first_cmd[failed[0]["payload"]["cmd_id"]]
        cmd_ms = _ms(cmd["ts"])
        # expires_at と cmd の ts は同じ時刻から作る
        assert _ms(cmd["payload"]["expires_at"]) == cmd_ms + 10_000, cmd
        elapsed.append(_ms(failed[0]["ts"]) - cmd_ms)
    assert len(elapsed) == _REPEAT
    short = [e for e in elapsed if e < _MARGIN_MS]
    assert not short, f"failed の ts が最初の cmd＋12秒より前：{short}（全体 {sorted(elapsed)}）"
    print(f"F2: {_REPEAT} 回、failed − 最初の cmd の ts：最小 {min(elapsed)} ms・最大 {max(elapsed)} ms")
