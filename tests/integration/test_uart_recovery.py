"""Phase 8 の結合テスト：UART デバイスの断と回復（共通仕様 v0.2.6 #56、CR-3）。

mcu-c-01 の代わりに pty の相手を置き、回線を止めて（HEARTBEAT の途絶）から同じ起動のまま戻す。
- 3秒の途絶で offline の state と DEVICE_OFFLINE
- 戻った有効なフレームで GET_STATUS が来る。STATE を返すまでは offline のまま（同じ起動の TELEMETRY は変換する）
- STATE を返すと online の state（bridged_by 付き）→ DEVICE_ONLINE の順
"""

from __future__ import annotations

import asyncio
import contextlib
import os
import pty
import time
from collections.abc import Iterator
from typing import Any

import pytest

from iotspec.constants import UART_OP_GET_STATUS
from iotspec.sim.mqtt import BrokerAddress
from iotspec.uart.frames import Ack, Cmd, FrameReader, Heartbeat, State, Telemetry, encode_frame

from .conftest import GatewayFactory, Observed, clear_retained, observing

pytestmark = pytest.mark.asyncio

_BOOT_ID = 0x0000C0DE
_ACK_DONE = 1


class LinePeer:
    """作品01 の代わり（pty の master 側）。talking の間は1秒ごとに HEARTBEAT と TELEMETRY を送り、
    answer が真なら GET_STATUS に STATE と ACK（done）で答える。uptime_ms は止めている間も進む（同じ起動）。"""

    def __init__(self) -> None:
        master, slave = pty.openpty()
        os.set_blocking(master, False)
        self.path = os.ttyname(slave)
        os.close(slave)  # iot-gw が開くまで slave は閉じておく（master が生きていれば消えない）
        self.master = master
        self.started = time.monotonic()
        self.seq: dict[int, int] = {}
        self.reader = FrameReader()
        self.talking = True
        self.answer = True
        self.cmds: list[tuple[float, Cmd]] = []
        self.held: list[Cmd] = []

    def uptime_ms(self) -> int:
        return int((time.monotonic() - self.started) * 1000)

    def next_seq(self, frame_type: int) -> int:
        n = self.seq.get(frame_type, 0)
        self.seq[frame_type] = (n + 1) % 65536
        return n

    def send(self, frame: Any) -> None:
        with contextlib.suppress(OSError):
            os.write(self.master, encode_frame(frame))

    def answer_state(self, cmd: Cmd) -> None:
        self.send(State(self.next_seq(State.TYPE), 0x0103, _BOOT_ID, 1000))
        self.send(Ack(self.next_seq(Ack.TYPE), cmd.cmd_ref, _ACK_DONE, 0, 0, 0))

    def get_status_since(self, since: float) -> list[Cmd]:
        return [c for at, c in self.cmds if at >= since and c.op == UART_OP_GET_STATUS]

    def _read(self) -> None:
        try:
            data = os.read(self.master, 4096)
        except (BlockingIOError, OSError):
            return
        for frame in self.reader.feed(data):
            if isinstance(frame, Cmd):
                self.cmds.append((time.monotonic(), frame))
                if frame.op == UART_OP_GET_STATUS:
                    if self.answer:
                        self.answer_state(frame)
                    else:
                        self.held.append(frame)

    async def run(self) -> None:
        next_tick = time.monotonic()
        while True:
            self._read()
            if time.monotonic() >= next_tick:
                next_tick += 1.0
                if self.talking:
                    up = self.uptime_ms()
                    self.send(Heartbeat(self.next_seq(Heartbeat.TYPE), up))
                    self.send(Telemetry(self.next_seq(Telemetry.TYPE), up, 2500, 0, 1, 0))
            await asyncio.sleep(0.05)

    def close(self) -> None:
        os.close(self.master)


@pytest.fixture
def peer(broker: BrokerAddress) -> Iterator[LinePeer]:
    line = LinePeer()
    yield line
    line.close()
    asyncio.run(clear_retained(broker, ("mcu-c-01",)))


def _mcu_c(seen: list[Observed], start: int = 0) -> list[dict[str, Any]]:
    """start 番目以降に届いた mcu-c-01 の state・telemetry と、gw-01 の mcu-c-01 についてのイベント。"""
    picked = []
    for o in seen[start:]:
        m = o.message
        if m is None or o.retain:
            continue  # 購読したときに残っていた retain（前のテストの state）は見ない
        if m.get("device_id") == "mcu-c-01" and m.get("schema") in ("iot.v1.state", "iot.v1.telemetry"):
            picked.append(m)
        elif (
            m.get("device_id") == "gw-01"
            and m.get("schema") == "iot.v1.event"
            and m["payload"].get("detail", {}).get("device_id") == "mcu-c-01"
        ):
            picked.append(m)
    return picked


def _is_online_state(m: dict[str, Any]) -> bool:
    return m["schema"] == "iot.v1.state" and m["payload"]["status"] == "online"


def _is_event(m: dict[str, Any], code: str) -> bool:
    return m["schema"] == "iot.v1.event" and m["payload"]["code"] == code


async def _until(predicate: Any, timeout: float) -> bool:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if predicate():
            return True
        await asyncio.sleep(0.1)
    return False


async def test_uart_outage_recovers_via_get_status_then_state(
    broker: BrokerAddress, gateway_factory: GatewayFactory, peer: LinePeer
) -> None:
    runner = asyncio.create_task(peer.run())
    try:
        async with observing(broker) as seen:
            gateway = await asyncio.to_thread(gateway_factory, peer.path)
            # 起動：最初のフレームで GET_STATUS → STATE で online
            assert await asyncio.to_thread(
                gateway.wait_for_log, r"event=device_status device=mcu-c-01 from=\S+ to=online", 15
            ), gateway.log()

            # 断：3秒の途絶で offline の state と DEVICE_OFFLINE
            peer.talking = False
            assert await _until(
                lambda: any(_is_event(m, "DEVICE_OFFLINE") for m in _mcu_c(seen)), 8
            ), gateway.log()
            offline = [m for m in _mcu_c(seen) if m["schema"] == "iot.v1.state" and m["payload"]["status"] == "offline"]
            assert offline and offline[-1]["payload"]["bridged_by"] == "gw-01"

            # 回復：同じ起動のまま有効なフレームが戻る。GET_STATUS には答えずに保留する
            peer.answer = False
            mark = len(seen)
            resumed = time.monotonic()
            peer.talking = True
            assert await _until(lambda: peer.held, 4), f"GET_STATUS が来ない:\n{gateway.log()}"
            assert "event=uart_recovery device=mcu-c-01" in gateway.log()
            await asyncio.sleep(1.5)
            waiting = _mcu_c(seen, mark)
            assert not [m for m in waiting if _is_online_state(m) or _is_event(m, "DEVICE_ONLINE")], waiting
            assert any(m["schema"] == "iot.v1.telemetry" for m in waiting), "STATE 待ちの間の TELEMETRY を変換しない"
            assert len({c.cmd_ref for c in peer.get_status_since(resumed)}) == 1, "GET_STATUS を重ねて出した"

            # STATE を返す：online の state（bridged_by 付き）→ DEVICE_ONLINE の順
            answered = len(seen)
            peer.answer_state(peer.held[0])
            assert await _until(
                lambda: any(_is_event(m, "DEVICE_ONLINE") for m in _mcu_c(seen, answered)), 4
            ), gateway.log()
            after = _mcu_c(seen, answered)
            states = [i for i, m in enumerate(after) if _is_online_state(m)]
            events = [i for i, m in enumerate(after) if _is_event(m, "DEVICE_ONLINE")]
            assert states and states[0] < events[0], after
            assert after[states[0]]["payload"]["bridged_by"] == "gw-01"
            assert len(events) == 1
        stats = gateway.stop()
        assert stats["device_mcu-c-01"] == "online"
    finally:
        runner.cancel()
        await asyncio.gather(runner, return_exceptions=True)
