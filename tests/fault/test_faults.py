"""障害注入（Phase 6、基本設計 第8章「障害と対応」）のうち、systemd を使わない項目。
systemd を使う項目（異常終了・ハングアップ・ディスク満杯）は scripts/fault-systemd.sh（make fault-systemd）。

| 障害 | 検知 | 対応 |
| ブローカー停止 | 接続断のコールバック | 指数バックオフで再接続。その間も UART の判定と指令は継続。復帰時に state を再公開し、購読をやり直す |
| UART の抜き差し | read エラー、デバイスファイル消失 | ポートを閉じて周期的に再オープン。mcu-c-01 を offline にして event |
| デバイス無応答 | ハートビート途絶、ACK タイムアウト | suspect → offline。そのデバイス宛の新規指令は即 FAILED |
| 不正・破損メッセージ | スキーマ検証、CRC | 破棄してカウンタ加算。同一送信元から大量ならログを抑制 |
| キュー満杯 | 投入失敗 | telemetry は破棄、重要メッセージは待機。破棄数を公開し ALERT 候補とする |

ブローカーの停止は、iot-gw と Mosquitto の間に置いた TCP の中継を止めて作る（open-questions #52）。
UART の抜き差しは、テストが作る pty とシンボリックリンクで作る（リンク先の pty を閉じると read が失敗し、
新しい pty にリンクを張り替えると再オープンが通る）。
"""

from __future__ import annotations

import asyncio
import contextlib
import json
import os
import pty
import re
import threading
import time
from collections.abc import AsyncIterator, Iterator
from pathlib import Path
from typing import Any

import pytest

from iotspec.clock import SystemClock
from iotspec.ids import new_ulid
from iotspec.sim.mqtt import BrokerAddress, client_for
from iotspec.uart.frames import Heartbeat, State, Telemetry, encode_frame
from integration.conftest import GatewayFactory, Observed, clear_retained, observing
from integration.test_history_gwctl import mcu_c_sim  # noqa: F401（fixture）
from integration.test_rules_mode import _CPP, _envelope, _events, _payloads, _request, _until

pytestmark = pytest.mark.asyncio


@pytest.fixture(autouse=True)
def _clear_retained_states(broker: BrokerAddress) -> Iterator[None]:
    yield
    asyncio.run(clear_retained(broker, ("mcu-cpp-01", "app-01", "mcu-c-01")))


# ------------------------------------------------------------ 部品


class BrokerRelay:
    """iot-gw と Mosquitto の間の TCP の中継。stop で全接続を切り、新しい接続も断る（ブローカー停止）。"""

    def __init__(self, target_host: str, target_port: int) -> None:
        self.target = (target_host, target_port)
        self.server: asyncio.base_events.Server | None = None
        self.port = 0
        self.writers: list[asyncio.StreamWriter] = []

    async def start(self) -> None:
        self.server = await asyncio.start_server(self._handle, "127.0.0.1", self.port)
        self.port = self.server.sockets[0].getsockname()[1]

    async def stop(self) -> None:
        assert self.server is not None
        self.server.close()
        # wait_closed は接続がすべて閉じるまで待つ（Python 3.12〜）ので、先に接続を切る
        for w in self.writers:
            w.close()
        self.writers.clear()
        await self.server.wait_closed()
        self.server = None

    async def _handle(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        try:
            up_reader, up_writer = await asyncio.open_connection(*self.target)
        except OSError:
            writer.close()
            return
        self.writers += [writer, up_writer]

        async def pipe(src: asyncio.StreamReader, dst: asyncio.StreamWriter) -> None:
            with contextlib.suppress(Exception):
                while data := await src.read(65536):
                    dst.write(data)
                    await dst.drain()
            dst.close()

        await asyncio.gather(pipe(reader, up_writer), pipe(up_reader, writer))


class UartPeer:
    """作品01 の代わり：pty の master 側で1秒ごとに STATE・HEARTBEAT・TELEMETRY を送る。iot-gw はリンクを開く。"""

    def __init__(self, link: Path) -> None:
        self.link = link
        self.master = -1
        self.seq: dict[int, int] = {}
        self.stop_event = threading.Event()
        self.thread: threading.Thread | None = None
        self.uptime = 0

    def _next(self, frame_type: int) -> int:
        n = self.seq.get(frame_type, 0)
        self.seq[frame_type] = (n + 1) % 65536
        return n

    def plug(self) -> None:
        master, slave = pty.openpty()
        os.set_blocking(master, False)
        path = os.ttyname(slave)
        os.close(slave)  # iot-gw が開くまで slave は閉じておく（master が生きていれば消えない）
        tmp = self.link.with_suffix(".new")
        with contextlib.suppress(FileNotFoundError):
            tmp.unlink()
        tmp.symlink_to(path)
        os.replace(tmp, self.link)  # 張り替え（新しい「デバイスファイル」）
        self.master = master
        self.stop_event.clear()
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def unplug(self) -> None:
        self.stop_event.set()
        if self.thread is not None:
            self.thread.join()
        os.close(self.master)  # slave 側の read が失敗し、デバイスファイルも消える
        self.master = -1

    def send(self, frame: Any) -> None:
        with contextlib.suppress(OSError):
            os.write(self.master, encode_frame(frame))

    def send_raw(self, data: bytes) -> None:
        with contextlib.suppress(OSError):
            os.write(self.master, data)

    def _run(self) -> None:
        while not self.stop_event.wait(1.0):
            self.uptime += 1000
            # iot-gw が開く前に書いた分は捨てられるので、STATE も毎秒送る（GET_STATUS への応答も兼ねる）
            self.send(State(self._next(State.TYPE), 0x0103, 0x00000042, 1000))
            self.send(Heartbeat(self._next(Heartbeat.TYPE), self.uptime))
            self.send(
                Telemetry(self._next(Telemetry.TYPE), self.uptime, 2500, 0, 1, 0)  # type: ignore[call-arg]
            )
            with contextlib.suppress(OSError):
                os.read(self.master, 4096)  # iot-gw の HEARTBEAT・CMD を読み捨てる


def _mcu_c_states(seen: list[Observed]) -> list[str]:
    return [p["status"] for p in _payloads(seen, "iot.v1.state", "mcu-c-01")]


def _device_events(seen: list[Observed], code: str, device: str) -> list[dict[str, Any]]:
    return [e for e in _events(seen, code) if e.get("detail", {}).get("device_id") == device]


# ------------------------------------------------------------ ブローカー停止


UART_COOL = """
rules:
  - id: uart-fan
    priority: auto
    when: {device: mcu-c-01, channel: temp_board, op: ">=", value: 20.0}
    then:
      - {action: command, device: mcu-c-01, op: set_actuator,
         args: {id: fan_main, level: 600}, lease: 6s, hold: true}
"""


async def test_broker_outage_keeps_uart_control_and_recovers(
    broker: BrokerAddress, gateway_factory: GatewayFactory, mcu_c_sim: str
) -> None:
    relay = BrokerRelay(broker.host, broker.port)
    await relay.start()
    gateway = await asyncio.to_thread(
        gateway_factory, mcu_c_sim, UART_COOL, None, {"mqtt": {"host": "127.0.0.1", "port": relay.port}}
    )
    async with observing(broker) as seen:
        assert await asyncio.to_thread(
            gateway.wait_for_log, r"event=rule_fired rule=uart-fan", 20
        ), gateway.log()
        # ---- ブローカー停止（12秒）
        await relay.stop()
        down_at = time.time()
        assert await asyncio.to_thread(gateway.wait_for_log, r"event=mqtt_disconnected", 5), gateway.log()
        await asyncio.sleep(12)
        log_during = gateway.log()
        # ---- 復帰（同じポートで中継を再開）
        await relay.start()
        up_at = time.time()
        assert await _until(lambda: gateway.log().count("event=mqtt_connected") >= 2, 40), gateway.log()
        # 復帰時に gw-01 の state を再公開する
        assert await _until(
            lambda: any(
                o.message is not None
                and o.message.get("device_id") == "gw-01"
                and o.message.get("schema") == "iot.v1.state"
                and _epoch(o.message["ts"]) >= up_at - 1
                for o in seen
            ),
            10,
        ), gateway.log()
        await asyncio.sleep(3)
    gateway.stop()
    # UART の判定と指令は止まらない：停止中もリースを更新し、作品01 の ACK が来ていた
    # （リースの更新は新しい cmd_id の指令。発火のときだけ cmd_issued を出すので、完了のログで数える）
    renewals = re.findall(
        r"event=cmd_finished cmd_id=(\S+) target=mcu-c-01 op=set_actuator state=DONE", log_during
    )
    assert len(set(renewals)) >= 3, log_during
    # 停止中の mcu-c-01 の cmd/ack は保持され、復帰後に届く（ts は停止中）
    held = [
        o.message
        for o in seen
        if o.message is not None
        and o.message.get("device_id") == "mcu-c-01"
        and o.message.get("schema") == "iot.v1.cmd_ack"
        and down_at <= _epoch(o.message["ts"]) <= up_at
    ]
    assert held, "ブローカー停止中の作品01 の ACK が復帰後に届かない"
    # 作品01 は上位断（10秒）を検知していない＝HEARTBEAT は止まらなかった
    assert not [e for e in _payloads(seen, "iot.v1.event", "mcu-c-01") if e["code"] == "UPSTREAM_LOST"]
    # 指数バックオフで再接続し、state を再公開した
    assert gateway.log().count("event=mqtt_connected") >= 2


def _epoch(ts: str) -> float:
    from iotspec.clock import parse_ts

    return parse_ts(ts).timestamp()


# ------------------------------------------------------------ UART の抜き差し


async def test_uart_unplug_marks_offline_and_replug_recovers(
    broker: BrokerAddress, gateway_factory: GatewayFactory, tmp_path: Path
) -> None:
    link = tmp_path / "ttyGW"
    peer = UartPeer(link)
    peer.plug()
    gateway = await asyncio.to_thread(gateway_factory, str(link))
    async with observing(broker) as seen:
        assert await asyncio.to_thread(
            gateway.wait_for_log, r"event=device_status device=mcu-c-01 from=\S+ to=online", 15
        ), gateway.log()
        peer.unplug()  # 抜く：read エラー → ポートを閉じる
        assert await _until(lambda: _device_events(seen, "DEVICE_OFFLINE", "mcu-c-01"), 10), gateway.log()
        assert "offline" in _mcu_c_states(seen)
        offline_state = [
            p for p in _payloads(seen, "iot.v1.state", "mcu-c-01") if p["status"] == "offline"
        ][0]
        assert offline_state["bridged_by"] == "gw-01"
        assert "event=uart_link_down" in gateway.log()
        await asyncio.sleep(3)  # 抜いたまま：周期的に開き直そうとする
        peer.plug()  # 挿す（新しいデバイスファイル）
        assert await _until(lambda: _device_events(seen, "DEVICE_ONLINE", "mcu-c-01"), 40), gateway.log()
        peer.unplug()
    gateway.stop()
    assert gateway.log().count("event=uart_link_up") >= 2


# ------------------------------------------------------------ デバイス無応答


async def test_unresponsive_device_times_out_then_offline_fails_immediately(
    broker: BrokerAddress, gateway_factory: GatewayFactory
) -> None:
    gateway = await asyncio.to_thread(gateway_factory, "/nonexistent/uart")
    async with observing(broker) as seen, client_for(broker, _CPP, unique=True) as dev:
        boot = f"{int(time.time()) & 0xFFFFFFFF:08x}"
        state = {
            "status": "online",
            "mode": "auto",
            "channels": [{"channel": "temp_air", "unit": "degC", "period_ms": 1000}],
            "actuators": [{"id": "fan_main", "min": 0, "max": 1000, "max_on_s": None}],
            "fw_version": "0.0.1",
        }
        await dev.publish(f"iot/v1/home/{_CPP}/state", _envelope("iot.v1.state", _CPP, 0, boot, state), qos=1)
        assert await asyncio.to_thread(
            gateway.wait_for_log, r"event=device_status device=mcu-cpp-01 from=\S+ to=online"
        ), gateway.log()
        first = {
            "request_id": new_ulid(SystemClock()),
            "kind": "manual",
            "target": _CPP,
            "op": "set_actuator",
            "args": {"id": "fan_main", "level": 500},
        }
        await _request(broker, first)  # ACK を返さない：最初の送信＋12秒で TIMED_OUT（v0.2.7 #60）
        assert await _until(lambda: _events(seen, "COMMAND_FAILED"), 15), gateway.log()
        assert _events(seen, "COMMAND_FAILED")[0]["detail"]["reason"] == "timeout"
        # 切断（LWT の代わりに offline の state）→ そのデバイス宛の新規の要求は即座に断る
        await dev.publish(
            f"iot/v1/home/{_CPP}/state",
            _envelope("iot.v1.state", _CPP, 1, boot, {**state, "status": "offline"}),
            qos=1,
        )
        assert await _until(lambda: _device_events(seen, "DEVICE_OFFLINE", _CPP), 5)
        second = {**first, "request_id": new_ulid(SystemClock())}
        sent = time.monotonic()
        await _request(broker, second)
        assert await _until(
            lambda: any(
                p["request_id"] == second["request_id"]
                for p in _payloads(seen, "iot.v1.request_ack", "gw-01")
            ),
            5,
        )
        reply = [
            p for p in _payloads(seen, "iot.v1.request_ack", "gw-01") if p["request_id"] == second["request_id"]
        ]
        assert reply[0]["status"] == "rejected" and reply[0]["reason"] == "target_offline"
        assert time.monotonic() - sent < 2
    gateway.stop()


# ------------------------------------------------------------ 不正・破損メッセージ


async def test_invalid_and_corrupt_messages_are_counted_and_logs_suppressed(
    broker: BrokerAddress, gateway_factory: GatewayFactory, tmp_path: Path
) -> None:
    link = tmp_path / "ttyGW"
    peer = UartPeer(link)
    peer.plug()
    gateway = await asyncio.to_thread(gateway_factory, str(link))
    assert await asyncio.to_thread(
        gateway.wait_for_log, r"event=device_status device=mcu-c-01 from=\S+ to=online", 15
    ), gateway.log()
    async with client_for(broker, _CPP, unique=True) as dev:
        for i in range(60):
            bad = b"{not json" if i % 2 else json.dumps({"schema": "iot.v1.telemetry", "seq": "x"}).encode()
            await dev.publish(f"iot/v1/home/{_CPP}/telemetry", bad, qos=1)
    for _ in range(20):
        peer.send_raw(b"\x05\x11\x22\x33\x00")  # CRC の合わない・壊れたフレーム
    await asyncio.sleep(2)
    stats = await asyncio.to_thread(gateway.gwctl, "stats")
    quality = stats["result"]["quality"]
    assert quality["mqtt_rejected"] >= 60, quality
    assert quality["uart_discarded"] >= 20, quality
    # 同じ送信元のログは10秒に1回に抑える
    assert gateway.log().count("event=mqtt_rejected sender=mcu-cpp-01") <= 2
    # 壊れたフレームのあとも正しいフレームは変換し続ける
    devices = await asyncio.to_thread(gateway.gwctl, "devices")
    mcu_c = [d for d in devices["result"] if d["device_id"] == "mcu-c-01"][0]
    assert mcu_c["status"] == "online"
    peer.unplug()
    gateway.stop()


# ------------------------------------------------------------ キュー満杯


TOGGLE = """
rules:
  - id: toggle
    priority: auto
    when: {device: mcu-cpp-01, channel: temp_air, op: ">=", value: 30.0}
    then:
      - {action: notify, level: info, message: "toggle"}
"""


async def test_queue_full_drops_and_reports_and_keeps_running(
    broker: BrokerAddress, gateway_factory: GatewayFactory
) -> None:
    gateway = await asyncio.to_thread(
        gateway_factory,
        "/nonexistent/uart",
        TOGGLE,
        None,
        {"queues": {"inbound": 16, "mqtt_out": 8, "history": 8}},
    )
    async with observing(broker) as seen, client_for(broker, _CPP, unique=True) as dev:
        boot = f"{int(time.time()) & 0xFFFFFFFF:08x}"
        state = {
            "status": "online",
            "mode": "auto",
            "channels": [{"channel": "temp_air", "unit": "degC", "period_ms": 1000}],
            "actuators": [],
            "fw_version": "0.0.1",
        }
        await dev.publish(f"iot/v1/home/{_CPP}/state", _envelope("iot.v1.state", _CPP, 0, boot, state), qos=1)
        await asyncio.sleep(1)
        # ルールが発火・解除を繰り返す値を大量に送る：gw-01 の event（毎秒10件まで）が mqtt-out にたまる
        for i in range(400):
            value = 31.0 if i % 2 == 0 else 29.0
            payload = {"readings": [{"channel": "temp_air", "value": value, "unit": "degC", "quality": "good"}]}
            await dev.publish(
                f"iot/v1/home/{_CPP}/telemetry", _envelope("iot.v1.telemetry", _CPP, i, boot, payload), qos=0
            )
        await asyncio.sleep(3)
        stats = await asyncio.to_thread(gateway.gwctl, "stats")
        queues = stats["result"]["process"]["queues"]
        assert queues["mqtt_out_dropped"] + queues["history_dropped"] > 0, queues
        # 破棄数を公開する（DATA_DROPPED、open-questions #54）。送信制限のあとで届く
        assert await _until(lambda: _events(seen, "DATA_DROPPED"), 30), gateway.log()
        assert {e["detail"]["source"] for e in _events(seen, "DATA_DROPPED")} <= {
            "mqtt_out",
            "history",
            "history_queue",
        }
        # mqtt_out の count は増分で、足しても捨てた件数（追い出しを含む）を超えない（v0.2.9 #69）
        counts = [
            e["detail"]["count"]
            for e in _events(seen, "DATA_DROPPED")
            if e["detail"]["source"] == "mqtt_out"
        ]
        stats = await asyncio.to_thread(gateway.gwctl, "stats")
        assert sum(counts) <= stats["result"]["process"]["queues"]["mqtt_out_dropped"], counts
        # 制御は止まらない
        rules = await asyncio.to_thread(gateway.gwctl, "rules")
        assert rules["ok"]
    gateway.stop()


async def test_uart_burst_evicts_from_inbound_and_reports_the_exact_count(
    broker: BrokerAddress, gateway_factory: GatewayFactory, tmp_path: Path
) -> None:
    """inbound で捨てた件数が gwctl・DATA_DROPPED で一致する（追い出しと、入らなかった電文。#65・#66）。"""
    link = tmp_path / "ttyGW"
    peer = UartPeer(link)
    peer.plug()
    gateway = await asyncio.to_thread(
        gateway_factory, str(link), None, None, {"queues": {"inbound": 8}}
    )
    async with observing(broker) as seen:
        assert await asyncio.to_thread(
            gateway.wait_for_log, r"event=device_status device=mcu-c-01 from=\S+ to=online", 15
        ), gateway.log()
        burst = b"".join(
            encode_frame(Telemetry(peer._next(Telemetry.TYPE), peer.uptime, 2500, 0, 1, 0))  # type: ignore[call-arg]
            for _ in range(100)
        )
        for _ in range(10):
            peer.send_raw(burst)
            await asyncio.sleep(0.05)

        def counts() -> list[int]:
            return [
                e["detail"]["count"]
                for e in _events(seen, "DATA_DROPPED")
                if e["detail"]["source"] == "inbound"
            ]

        await asyncio.sleep(1)
        stats = await asyncio.to_thread(gateway.gwctl, "stats")
        queues = stats["result"]["process"]["queues"]
        assert queues["inbound_evicted"] > 0, stats["result"]["process"]
        lost = queues["inbound_evicted"] + queues["inbound_dropped"]
        assert await _until(lambda: sum(counts()) >= lost, 30), (lost, counts())
        assert sum(counts()) == lost, (lost, counts())
        assert stats["result"]["quality"]["queue_dropped"] >= lost
        assert len(counts()) < lost, (lost, counts())  # まとめて知らせている
    peer.unplug()
    gateway.stop()
