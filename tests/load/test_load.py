"""負荷試験（Phase 6、基本設計 NFR-01〜03）。make load（LOAD_SECONDS で NFR-02 の長さ）。

- NFR-01：毎秒100件で、イベント受信から指令送信までの p99 が100ms以内。受信（event=mqtt_in msg_id）と
  指令の送信（event=mqtt_out kind=cmd cmd_id）を、core のログ（event=cmd_issued cmd_id trigger_msg_id）で
  結んで求める（NFR-08、open-questions #55）
- NFR-02：毎秒200件を LOAD_SECONDS 秒（CI の PR は300秒、週次・手動・手元は3600秒）流してもキューが
  満杯にならない（inbound・mqtt-out・history で捨てた・追い出した件数が0）
- NFR-03：RSS と CPU 使用率（PC での参考値。Raspberry Pi での実測は実機フェーズ）

結果は build/load-results.md と build/load-results.json に書く（README の表のもと）。
"""

from __future__ import annotations

import asyncio
import json
import os
import re
import statistics
import sys
import time
from datetime import datetime
from pathlib import Path
from typing import Any

import pytest

from iotspec.sim.mqtt import BrokerAddress
from integration.conftest import GatewayFactory

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "loadgen"))
import loadgen  # noqa: E402

pytestmark = pytest.mark.asyncio

LOAD_SECONDS = float(os.environ.get("LOAD_SECONDS", "300"))
LOAD_USERS = int(os.environ.get("LOAD_USERS", "40"))
NFR01_SECONDS = 60.0
NFR01_RATE = 100.0
NFR02_RATE = 200.0
P99_LIMIT_MS = 100.0

_TS = r"(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z)"
IN_RE = re.compile(_TS + r" level=\w+ event=mqtt_in msg_id=(\S+) device=load-\d+ kind=telemetry")
ISSUED_RE = re.compile(r"event=cmd_issued cmd_id=(\S+) rule=load-trigger-\d+ \S+ trigger_msg_id=(\S+)")
OUT_RE = re.compile(_TS + r" level=\w+ event=mqtt_out kind=cmd msg_id=\S+ cmd_id=(\S+)")


def _ms(ts: str) -> float:
    return datetime.fromisoformat(ts.replace("Z", "+00:00")).timestamp() * 1000.0


def latencies(log: str) -> list[float]:
    """受信 → 指令の送信（ミリ秒）。指令ごとに最初の送信で測る。"""
    received = {m.group(2): _ms(m.group(1)) for m in IN_RE.finditer(log)}
    trigger_of = {m.group(1): m.group(2) for m in ISSUED_RE.finditer(log)}
    sent: dict[str, float] = {}
    for m in OUT_RE.finditer(log):
        sent.setdefault(m.group(2), _ms(m.group(1)))
    result = []
    for cmd_id, msg_id in trigger_of.items():
        if cmd_id in sent and msg_id in received:
            result.append(sent[cmd_id] - received[msg_id])
    return result


def percentile(values: list[float], p: float) -> float:
    ordered = sorted(values)
    k = max(0, min(len(ordered) - 1, int(round(p / 100.0 * len(ordered) + 0.5)) - 1))
    return ordered[k]


class ResourceSampler:
    """iot-gw のプロセスの RSS（最大）と CPU 使用率（平均）を /proc から測る（NFR-03 の参考値）。"""

    def __init__(self, pid: int) -> None:
        self.pid = pid
        self.rss_kb: list[int] = []
        self.tick = os.sysconf("SC_CLK_TCK")

    def _cpu_ticks(self) -> int:
        fields = Path(f"/proc/{self.pid}/stat").read_text().rsplit(")", 1)[1].split()
        return int(fields[11]) + int(fields[12])  # utime + stime

    def _rss(self) -> int:
        for line in Path(f"/proc/{self.pid}/status").read_text().splitlines():
            if line.startswith("VmRSS:"):
                return int(line.split()[1])
        return 0

    async def run(self, seconds: float) -> dict[str, float]:
        start_ticks, start = self._cpu_ticks(), time.monotonic()
        end = start + seconds
        while time.monotonic() < end:
            self.rss_kb.append(self._rss())
            await asyncio.sleep(1.0)
        elapsed = time.monotonic() - start
        cpu = 100.0 * (self._cpu_ticks() - start_ticks) / self.tick / elapsed
        return {
            "rss_max_mb": max(self.rss_kb) / 1024.0,
            "rss_mean_mb": statistics.fmean(self.rss_kb) / 1024.0,
            "cpu_pct": cpu,
        }


def _drops(stats: dict[str, Any]) -> dict[str, int]:
    q = stats["result"]["process"]["queues"]
    h = stats["result"]["process"]["history"]
    return {
        "inbound_dropped": q["inbound_dropped"],
        "inbound_evicted": q["inbound_evicted"],
        "mqtt_out_dropped": q["mqtt_out_dropped"],
        "history_dropped": q["history_dropped"],
        "history_buffer_dropped": h["dropped"],
        "uart_heartbeat_skipped": q["heartbeat_skipped"],
    }


async def test_nfr01_nfr02_nfr03(broker: BrokerAddress, gateway_factory: GatewayFactory) -> None:
    triggers = 4
    gateway = await asyncio.to_thread(
        gateway_factory,
        "/nonexistent/uart",
        loadgen.rules_yaml(triggers),
        None,
        {"log_level": "debug"},
    )
    pid = gateway.process.pid
    # ---- NFR-01：毎秒100件
    sampler = ResourceSampler(pid)
    a, usage_a = await asyncio.gather(
        loadgen.run(broker, NFR01_RATE, NFR01_SECONDS, LOAD_USERS, triggers),
        sampler.run(NFR01_SECONDS),
    )
    await asyncio.sleep(2)
    lat_a = latencies(gateway.log())
    # ---- NFR-02：毎秒200件を LOAD_SECONDS 秒（指令は毎秒10件の送信上限の内に収める）
    sampler_b = ResourceSampler(pid)
    b, usage_b = await asyncio.gather(
        loadgen.run(broker, NFR02_RATE, LOAD_SECONDS, LOAD_USERS, 2),
        sampler_b.run(LOAD_SECONDS),
    )
    await asyncio.sleep(3)
    stats = await asyncio.to_thread(gateway.gwctl, "stats")
    drops = _drops(stats)
    final = gateway.stop()
    lat_all = latencies(gateway.log())
    lat_b = lat_all[len(lat_a):]
    result = {
        "nfr01": {
            "rate": NFR01_RATE,
            "seconds": NFR01_SECONDS,
            "sent": a.sent,
            "samples": len(lat_a),
            "p50_ms": percentile(lat_a, 50) if lat_a else None,
            "p95_ms": percentile(lat_a, 95) if lat_a else None,
            "p99_ms": percentile(lat_a, 99) if lat_a else None,
            "max_ms": max(lat_a) if lat_a else None,
        },
        "nfr02": {
            "rate": NFR02_RATE,
            "seconds": LOAD_SECONDS,
            "sent": b.sent,
            "achieved_rate": b.sent / max(1e-9, b.finished - b.started),
            "p99_ms_at_200": percentile(lat_b, 99) if lat_b else None,
            "drops": drops,
            "final_inbound_dropped": int(final.get("inbound_dropped", "-1")),
            "final_mqtt_out_dropped": int(final.get("mqtt_out_dropped", "-1")),
        },
        "nfr03": {"at_100": usage_a, "at_200": usage_b},
    }
    out = ROOT / "build"
    out.mkdir(exist_ok=True)
    (out / "load-results.json").write_text(json.dumps(result, indent=2, ensure_ascii=False))
    (out / "load-results.md").write_text(_markdown(result))
    print(_markdown(result))
    # ---- 判定
    assert len(lat_a) >= 100, f"NFR-01 の測定点が少ない：{len(lat_a)}"
    assert result["nfr01"]["p99_ms"] <= P99_LIMIT_MS, result["nfr01"]
    assert all(v == 0 for v in drops.values()), drops
    assert result["nfr02"]["final_inbound_dropped"] == 0
    assert result["nfr02"]["final_mqtt_out_dropped"] == 0
    assert result["nfr02"]["achieved_rate"] >= NFR02_RATE * 0.95, result["nfr02"]


def _markdown(r: dict[str, Any]) -> str:
    n1, n2, n3 = r["nfr01"], r["nfr02"], r["nfr03"]
    fmt = lambda v: "-" if v is None else f"{v:.1f}"  # noqa: E731
    return "\n".join(
        [
            "| 要件 | 条件 | 結果 | 基準 |",
            "| --- | --- | --- | --- |",
            f"| NFR-01 応答性 | 毎秒{n1['rate']:.0f}件・{n1['seconds']:.0f}秒、指令 {n1['samples']} 件 | "
            f"p50 {fmt(n1['p50_ms'])}ms・p95 {fmt(n1['p95_ms'])}ms・**p99 {fmt(n1['p99_ms'])}ms**"
            f"・最大 {fmt(n1['max_ms'])}ms | p99 ≤ 100ms |",
            f"| NFR-02 処理量 | 毎秒{n2['rate']:.0f}件・{n2['seconds']:.0f}秒（実績 毎秒{n2['achieved_rate']:.1f}件、"
            f"{n2['sent']} 件） | キューの破棄・追い出し **{sum(n2['drops'].values())} 件**"
            f"（p99 {fmt(n2['p99_ms_at_200'])}ms） | 0 件 |",
            f"| NFR-03 資源（PC の参考値） | 毎秒100件 | RSS 最大 {n3['at_100']['rss_max_mb']:.1f}MB・"
            f"CPU {n3['at_100']['cpu_pct']:.1f}% | Raspberry Pi 5 で RSS 64MB・CPU 10% 以内（実機フェーズ） |",
            f"| NFR-03 資源（PC の参考値） | 毎秒200件 | RSS 最大 {n3['at_200']['rss_max_mb']:.1f}MB・"
            f"CPU {n3['at_200']['cpu_pct']:.1f}% | 同上 |",
            "",
        ]
    )
