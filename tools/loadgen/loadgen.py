"""負荷生成（Phase 6、NFR-01〜03）。load-01〜load-NN の名義で state と telemetry を送る。

- 各デバイスは自分のトピックにだけ送る（共通仕様の ACL のパターン %u。#51）。1デバイスあたりの送信は
  発信元ごとの上限（毎秒10件）以内に収める（毎秒200件なら40デバイスで各5件）
- 先頭の trigger_devices 台は、temp_air をルールが反応する値（60.0）と反応しない値（20.0）で交互に送る。
  iot-gw のルール（`load-NN` の temp_air >= 50 で fan の指令）が発火するたびに指令が出る（NFR-01 の起点）
- 届いた cmd には done を返す（cmd/ack）

    python tools/loadgen/loadgen.py --rate 200 --seconds 60 --users 40

結合テストと同じく、ブローカーは IOTSPEC_MQTT_URL、パスワードは IOTSPEC_MQTT_PASSWORD から読む。
"""

from __future__ import annotations

import argparse
import asyncio
import contextlib
import json
import time
from dataclasses import dataclass, field
from datetime import UTC, datetime
from typing import Any

from iotspec.clock import SystemClock, format_ts
from iotspec.ids import new_ulid
from iotspec.sim.mqtt import BrokerAddress, broker_from_env, client_for

TRIGGER_HIGH = 60.0
TRIGGER_LOW = 20.0
NORMAL_VALUE = 25.0


def device_name(i: int) -> str:
    return f"load-{i:02d}"


def rules_yaml(trigger_devices: int) -> str:
    """iot-gw に入れるルール：trigger の各デバイスの temp_air >= 50 で、そのデバイスの fan に指令。"""
    lines = ["rules:"]
    for i in range(1, trigger_devices + 1):
        name = device_name(i)
        lines += [
            f"  - id: load-trigger-{i:02d}",
            "    priority: auto",
            f'    when: {{device: {name}, channel: temp_air, op: ">=", value: 50.0}}',
            "    then:",
            f"      - {{action: command, device: {name}, op: set_actuator,",
            "         args: {id: fan_main, level: 800}, lease: 30s}",
        ]
    return "\n".join(lines) + "\n"


@dataclass
class LoadStats:
    sent: int = 0
    triggers: int = 0
    acks: int = 0
    started: float = 0.0
    finished: float = 0.0
    per_device: dict[str, int] = field(default_factory=dict)


def _envelope(schema: str, device: str, seq: int, boot: str, payload: dict[str, Any]) -> bytes:
    return json.dumps(
        {
            "schema": schema,
            "msg_id": new_ulid(SystemClock()),
            "device_id": device,
            "seq": seq,
            "boot_id": boot,
            "ts": format_ts(datetime.now(UTC)),
            "ts_source": "device",
            "payload": payload,
        }
    ).encode()


async def _device(
    broker: BrokerAddress,
    name: str,
    rate: float,
    seconds: float,
    trigger: bool,
    stats: LoadStats,
    ready: asyncio.Event,
    go: asyncio.Event,
) -> None:
    boot = f"{(hash(name) ^ int(time.time())) & 0xFFFFFFFF:08x}"
    seq = {"state": 0, "telemetry": 0, "cmd/ack": 0}
    period_ms = max(1, int(1000 / rate))
    async with client_for(broker, name, unique=True) as client:
        await client.subscribe(f"iot/v1/home/{name}/cmd", qos=1)

        async def ack_loop() -> None:
            async for message in client.messages:
                cmd = json.loads(message.payload)["payload"]  # type: ignore[arg-type]
                ack = {"cmd_id": cmd["cmd_id"], "status": "done", "limited": False, "reason": None}
                if cmd.get("op") == "set_actuator":
                    ack["applied"] = {"level": cmd["args"]["level"]}
                await client.publish(
                    f"iot/v1/home/{name}/cmd/ack",
                    _envelope("iot.v1.cmd_ack", name, seq["cmd/ack"], boot, ack),
                    qos=1,
                )
                seq["cmd/ack"] += 1
                stats.acks += 1

        acker = asyncio.create_task(ack_loop())
        state = {
            "status": "online",
            "mode": "auto",
            "channels": [{"channel": "temp_air", "unit": "degC", "period_ms": period_ms}],
            "actuators": [{"id": "fan_main", "min": 0, "max": 1000, "max_on_s": None}],
            "fw_version": "0.0.1",
        }
        await client.publish(
            f"iot/v1/home/{name}/state", _envelope("iot.v1.state", name, 0, boot, state), qos=1
        )
        ready.set()
        await go.wait()
        interval = 1.0 / rate
        start = time.monotonic()
        n = 0
        while time.monotonic() - start < seconds:
            if trigger:
                value = TRIGGER_HIGH if n % 2 == 0 else TRIGGER_LOW
                stats.triggers += n % 2 == 0
            else:
                value = NORMAL_VALUE
            payload = {"readings": [{"channel": "temp_air", "value": value, "unit": "degC", "quality": "good"}]}
            await client.publish(
                f"iot/v1/home/{name}/telemetry",
                _envelope("iot.v1.telemetry", name, seq["telemetry"], boot, payload),
                qos=0,
            )
            seq["telemetry"] += 1
            stats.sent += 1
            n += 1
            # 送る時刻を固定の間隔に合わせる（遅れても詰めて送らない）
            await asyncio.sleep(max(0.0, start + n * interval - time.monotonic()))
        await asyncio.sleep(1.0)  # 最後の指令の ACK を返す
        acker.cancel()
        with contextlib.suppress(asyncio.CancelledError):
            await acker
    stats.per_device[name] = n


async def run(
    broker: BrokerAddress, rate: float, seconds: float, users: int, trigger_devices: int
) -> LoadStats:
    """rate（毎秒の件数、全体）で seconds 秒送る。trigger_devices 台は交互に値を変える。"""
    stats = LoadStats()
    per_device = rate / users
    if per_device > 10:
        raise ValueError(f"1デバイスあたり毎秒{per_device:g}件は上限（毎秒10件）を超える。users を増やす")
    go = asyncio.Event()
    readies = [asyncio.Event() for _ in range(users)]
    tasks = [
        asyncio.create_task(
            _device(broker, device_name(i + 1), per_device, seconds, i < trigger_devices, stats, readies[i], go)
        )
        for i in range(users)
    ]
    await asyncio.gather(*(r.wait() for r in readies))
    await asyncio.sleep(1.0)  # state の取り込みを待つ
    stats.started = time.time()
    go.set()
    await asyncio.gather(*tasks)
    stats.finished = time.time()
    return stats


def main() -> None:
    parser = argparse.ArgumentParser(description="iot-gw の負荷生成（NFR-01〜03）")
    parser.add_argument("--rate", type=float, default=100.0, help="毎秒の件数（全体）")
    parser.add_argument("--seconds", type=float, default=60.0)
    parser.add_argument("--users", type=int, default=40, help="load-01〜load-NN")
    parser.add_argument("--triggers", type=int, default=4, help="ルールを発火させるデバイスの数")
    args = parser.parse_args()
    stats = asyncio.run(run(broker_from_env(), args.rate, args.seconds, args.users, args.triggers))
    print(json.dumps(stats.__dict__, ensure_ascii=False))


if __name__ == "__main__":
    main()
