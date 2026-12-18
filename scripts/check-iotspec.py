"""開発用コンテナに入った iotspec が、作品03 の前提とする共通仕様の検査を持つことを確かめる。

uv は版番号が同じだと前に作ったパッケージを使い回すことがあるので、イメージを作るときに確かめる
（deploy/Dockerfile.dev）。v0.2.3 #48：SYSTEM_MODE_CHANGED の detail.from・to が必須。
v0.2.5 #52：BOOT の detail.platform_reason は空でない文字列。
v0.2.6 #56〜#58：契約テストの gw-01 に startup_heartbeat_get_status・uart_recovery_get_status・boot_after_online。
v0.2.7 #60・#64：契約テストの gw-01 に cmd_expires_at。
v0.2.9 #66・#67：CLOCK_SKEW などの detail が必須、契約テストの gw-01 に request_ack_limited。
"""

from __future__ import annotations

import shutil
import subprocess
import sys

from iotspec.schema import validate


def event(code: str, detail: dict[str, object]) -> dict[str, object]:
    return {
        "schema": "iot.v1.event",
        "msg_id": "01JD3R0A5K7M2N4P6R8T0V2X4Y",
        "device_id": "gw-01",
        "seq": 0,
        "boot_id": "0badcafe",
        "ts": "2026-11-26T06:00:00.000Z",
        "ts_source": "device",
        "payload": {"code": code, "severity": "info", "detail": detail},
    }


def main() -> int:
    problems = []
    if not validate(event("SYSTEM_MODE_CHANGED", {"to": "NORMAL"})):
        problems.append("SYSTEM_MODE_CHANGED の detail.from を検査しない（#48）")
    if validate(event("SYSTEM_MODE_CHANGED", {"from": "EMERGENCY", "to": "NORMAL", "reason": "x"})):
        problems.append("正しい SYSTEM_MODE_CHANGED を拒否する")
    if not validate(event("RULE_FIRED", {})):
        problems.append("RULE_FIRED の detail.rule_id を検査しない（#47）")
    if validate(event("BOOT", {"reset_reason": "power_on", "platform_reason": "ESP_RST_POWERON"})):
        problems.append("platform_reason 付きの BOOT を拒否する（#52）")
    if not validate(event("BOOT", {"reset_reason": "power_on", "platform_reason": ""})):
        problems.append("BOOT の platform_reason を検査しない（#52）")
    if not validate(event("DATA_DROPPED", {"source": "mqtt_out"})):
        problems.append("DATA_DROPPED の detail.count を検査しない（#66）")
    contract = shutil.which("iotspec-contract")
    listed = (
        subprocess.run(
            [contract, "--role", "gw-01", "--list"], capture_output=True, text=True, check=False
        ).stdout
        if contract
        else ""
    )
    for name in (
        "startup_heartbeat_get_status",
        "uart_recovery_get_status",
        "boot_after_online",
        "cmd_expires_at",
        "request_ack_limited",
    ):
        if f"{name}:" not in listed:
            problems.append(f"契約テストの gw-01 に {name} がない（v0.2.6・v0.2.7・v0.2.9）")
    for p in problems:
        print(f"iotspec の版が古い: {p}", file=sys.stderr)
    if not problems:
        print("iotspec：#47・#48・#52・#56〜#58・#60・#66・#67 の検査あり")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
