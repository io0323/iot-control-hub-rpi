#!/usr/bin/env bash
# 障害注入のうち systemd を使う項目（基本設計 第8章、NFR-04・06・07）。make fault-systemd がホストで呼ぶ。
#   scripts/fault-systemd.sh <ビルドディレクトリ（release）> <結果の Markdown>
# systemd を PID 1 で動かすコンテナに、本番と同じユニット・sysusers・tmpfiles で iot-gw を入れ、
# 起動・異常終了（SIGKILL）・ハングアップ（SIGSTOP → ウォッチドッグ）・ディスク満杯・再読込・停止を確かめる。
set -euo pipefail
BUILD_DIR=$1
OUT=$2
IMAGE=${SYSTEMD_IMAGE:?}
NETWORK=${NETWORK:-iot-gw_default}
PASSWORD=${IOTSPEC_MQTT_PASSWORD:-iotspec-dev}
NAME=iot-gw-systemd
DB=/var/lib/iot-gw/history.db
SOCK=/run/iot-gw/gwctl.sock
FAILED=0
ROWS=()

ex() { docker exec "$NAME" "$@"; }
prop() { ex systemctl show -p "$1" --value iot-gw; }
gwctl() { ex /usr/local/bin/gwctl --socket "$SOCK" --json "$@"; }
sql() { ex python3 -c "import sqlite3,sys; print(sqlite3.connect('file:$DB?mode=ro', uri=True).execute(sys.argv[1]).fetchone()[0])" "$1"; }
# grep -q は一致した時点で抜け、journalctl が SIGPIPE で終わる（pipefail で失敗になる）ので、全部読む grep -c を使う
has_log() { ex journalctl -u iot-gw --no-pager | grep -c "$@" >/dev/null; }
mode_log() { ex journalctl -u iot-gw --no-pager | grep -c "event=system_mode .*$1" || true; }
now_ms() { python3 -c 'import time; print(int(time.time()*1000))'; }
row() {  # 障害 / 注入のしかた / 期待する対応 / 結果
  ROWS+=("| $1 | $2 | $3 | $4 |")
  case "$4" in 合格*) ;; *) FAILED=1 ;; esac
  echo "[$4] $1"
}
wait_active() {  # 新しい MainPID で active になるまで（秒）を返す
  local old=$1 limit=$2 start pid state
  start=$(now_ms)
  while :; do
    pid=$(prop MainPID); state=$(prop ActiveState)
    if [ "$pid" != "0" ] && [ "$pid" != "$old" ] && [ "$state" = active ]; then break; fi
    if [ $(( $(now_ms) - start )) -gt $(( limit * 1000 )) ]; then echo -1; return; fi
    sleep 0.1
  done
  echo $(( $(now_ms) - start ))
}

docker rm -f "$NAME" >/dev/null 2>&1 || true
docker run -d --name "$NAME" --privileged --cgroupns=host \
  -v /sys/fs/cgroup:/sys/fs/cgroup:rw --tmpfs /run --tmpfs /run/lock \
  --tmpfs /var/lib/iot-gw:size=16m,mode=0755 \
  --network "$NETWORK" -v "$PWD:/work" "$IMAGE" >/dev/null
trap 'docker logs "$NAME" >/dev/null 2>&1; docker rm -f "$NAME" >/dev/null 2>&1 || true' EXIT
for _ in $(seq 60); do
  state=$(ex systemctl is-system-running 2>/dev/null || true)
  case "$state" in running|degraded) break ;; esac
  sleep 0.5
done

# Docker のマウントは private のまま。systemd（252）は LoadCredential の ramfs を別の名前空間で
# 作って移すので、shared にしないとサービスから $CREDENTIALS_DIRECTORY が空に見える（実機では起きない）
ex mount --make-rshared /

# ---- 実機と同じ手順で入れる（scripts/install.sh と同じ中身）
ex sh -c "cmake --install /work/$BUILD_DIR --prefix /usr/local >/dev/null"
ex install -D -m 0644 /work/deploy/systemd/iot-gw.sysusers /usr/lib/sysusers.d/iot-gw.conf
ex install -D -m 0644 /work/deploy/systemd/iot-gw.tmpfiles /usr/lib/tmpfiles.d/iot-gw.conf
ex install -D -m 0644 /work/deploy/systemd/iot-gw.service /etc/systemd/system/iot-gw.service
ex systemd-sysusers /usr/lib/sysusers.d/iot-gw.conf
ex systemd-tmpfiles --create /usr/lib/tmpfiles.d/iot-gw.conf
ex sh -c 'cp /work/deploy/etc/iot-gw/*.yaml /etc/iot-gw/'
# コンテナ用：ブローカーは compose の mosquitto、UART は無い（開けないパスで再オープンを続ける）
ex sed -i 's/^  host: localhost/  host: mosquitto/; s#^  path: /dev/ttyAMA0#  path: /dev/ttyGW0#' /etc/iot-gw/gateway.yaml
ex sh -c "printf %s '$PASSWORD' > /etc/iot-gw/credentials/mqtt_password && chmod 0600 /etc/iot-gw/credentials/mqtt_password"
ex systemctl daemon-reload

# ---- 起動（NFR-06）：Type=notify の READY=1 まで
start=$(now_ms)
if ex systemctl start iot-gw; then
  took=$(( $(now_ms) - start ))
  pid=$(prop MainPID)
  user=$(ex ps -o user= -p "$pid" | tr -d ' ')
  groups=$(ex sh -c "grep ^Groups: /proc/$pid/status")
  dialout=$(ex getent group dialout | cut -d: -f3)
  ex journalctl -u iot-gw -o short-precise --no-pager | grep -v "level=debug" | head -15 || true
  if [ "$user" = iotgw ] && echo "$groups" | grep -qw "$dialout" && [ "$took" -le 3000 ]; then
    row "起動（NFR-06・07）" "systemctl start（Type=notify、ProtectSystem=strict）" "3秒以内に READY=1。専用ユーザー iotgw・補助グループ dialout" "合格：${took}ms、user=$user"
  else
    row "起動（NFR-06・07）" "systemctl start" "3秒以内に READY=1、iotgw・dialout" "不合格：${took}ms user=$user $groups"
  fi
else
  row "起動（NFR-06・07）" "systemctl start" "READY=1" "不合格：起動しない"
  ex journalctl -u iot-gw --no-pager | tail -30
  exit 1
fi
if gwctl rules | grep -q '"ok":true'; then
  row "管理ソケット（FR-15）" "RuntimeDirectory の /run/iot-gw/gwctl.sock に gwctl" "応答する" "合格"
else
  row "管理ソケット（FR-15）" "gwctl rules" "応答する" "不合格"
fi

# ---- 異常終了（NFR-04）：確定した履歴を作ってから SIGKILL
gwctl cmd mcu-cpp-01 get_status >/dev/null || true
sleep 1
before=$(sql "SELECT count(*) FROM requests")
pid=$(prop MainPID); restarts=$(prop NRestarts)
ex kill -KILL "$pid"
took=$(wait_active "$pid" 15)
after=$(sql "SELECT count(*) FROM requests")
if [ "$took" -ge 0 ] && [ "$took" -le 5000 ] && [ "$after" -ge "$before" ] && [ "$before" -ge 1 ] \
   && [ "$(prop NRestarts)" -gt "$restarts" ]; then
  row "異常終了（NFR-04）" "kill -KILL（MainPID）" "Restart=on-failure で5秒以内に起動し直し、直前に確定した履歴が残る" "合格：${took}ms で再起動、requests ${before}→${after} 行"
else
  row "異常終了（NFR-04）" "kill -KILL" "5秒以内に再起動、履歴が残る" "不合格：${took}ms、requests ${before}→${after}"
fi
if has_log "event=history_restored"; then
  row "異常終了後の復元" "再起動のログ" "未完了の指令を restart で閉じ、直近の要求を読み込む" "合格"
else
  row "異常終了後の復元" "再起動のログ" "history_restored" "不合格"
fi

# ---- ハングアップ：SIGSTOP で止める → WATCHDOG=1 が途絶え、WatchdogSec（10秒）で止めて起動し直す
pid=$(prop MainPID); restarts=$(prop NRestarts)
ex kill -STOP "$pid"
took=$(wait_active "$pid" 40)
if [ "$took" -ge 0 ] && [ "$(prop NRestarts)" -gt "$restarts" ] \
   && has_log -i "watchdog timeout"; then
  row "ハングアップ" "kill -STOP（MainPID）" "WATCHDOG=1 が途絶え、systemd が止めて起動し直す" "合格：${took}ms で再起動（WatchdogSec=10s）"
else
  row "ハングアップ" "kill -STOP" "ウォッチドッグで再起動" "不合格：${took}ms"
fi

# ---- ディスク満杯：StateDirectory（tmpfs 16MB）を埋める → 書き込み失敗を保持して再試行、制御は止めない
ex sh -c 'dd if=/dev/zero of=/var/lib/iot-gw/fill bs=1M 2>/dev/null || true'
for i in 1 2 3 4 5; do gwctl cmd mcu-cpp-01 get_status >/dev/null || true; done
sleep 2
stats=$(gwctl stats)
failures=$(echo "$stats" | python3 -c 'import json,sys; print(json.load(sys.stdin)["result"]["process"]["history"]["write_failures"])')
buffered=$(echo "$stats" | python3 -c 'import json,sys; print(json.load(sys.stdin)["result"]["process"]["history"]["buffered"])')
alive=$(gwctl rules | grep -c '"ok":true' || true)
alert=$(mode_log "from=NORMAL to=ALERT reason=history_write_failed")
early=$(mode_log "reason=history_write_recovered")  # 書けない間に戻っていないこと
ex rm -f /var/lib/iot-gw/fill
sleep 3
stats=$(gwctl stats)
buffered_after=$(echo "$stats" | python3 -c 'import json,sys; print(json.load(sys.stdin)["result"]["process"]["history"]["buffered"])')
normal=$(mode_log "from=ALERT to=NORMAL reason=history_write_recovered")
sleep 1  # モードの変化の行も履歴に書かれるまで
rows=$(sql "SELECT count(*) FROM system_mode_log WHERE reason IN ('history_write_failed','history_write_recovered')")
if [ "$alert" = 1 ] && [ "$early" = 0 ] && [ "$normal" = 1 ] && [ "$rows" = 2 ] && [ "$failures" -ge 1 ] && [ "$buffered" -ge 1 ] && [ "$alive" = 1 ] && [ "$buffered_after" = 0 ] \
   && has_log "event=history_write_recovered"; then
  row "DB 書き込み失敗・ディスク満杯" "StateDirectory の tmpfs を dd で埋める" "書けない間はメモリに保持（最大1万件）して再試行し、制御は止めない。ALERT に入り、空いたら書き込んで NORMAL に戻る" "合格：失敗 ${failures} 回、保持 ${buffered} 件 → 0 件、NORMAL → ALERT → NORMAL"
else
  row "DB 書き込み失敗・ディスク満杯" "tmpfs を埋める" "保持して再試行、制御は続ける、ALERT → 回復で NORMAL" "不合格：failures=$failures buffered=$buffered→$buffered_after alive=$alive alert=$alert early=$early normal=$normal rows=$rows"
fi

# ---- 再読込（ExecReload = SIGHUP）
ex systemctl reload iot-gw
sleep 1
if has_log "event=reloaded"; then
  row "再読込（FR-07）" "systemctl reload（SIGHUP）" "3つの設定を読み直して入れ替える" "合格"
else
  row "再読込（FR-07）" "systemctl reload" "event=reloaded" "不合格"
fi

# ---- 意図した再起動（systemctl restart）→ 正常停止の印が残り、次の BOOT は software
pid=$(prop MainPID)
ex systemctl restart iot-gw
wait_active "$pid" 15 >/dev/null
sleep 1

# ---- gw-01 の BOOT のリセット要因（詳細設計 4.x）：起動 → SIGKILL → SIGSTOP → restart の順
reasons=$(ex journalctl -u iot-gw --no-pager | grep -o "event=boot reset_reason=[a-z_]* platform_reason=[a-z_]*" \
  | sed 's/event=boot reset_reason=//; s/ platform_reason=/:/' | paste -sd, -)
expected="power_on:no_previous_record,watchdog:same_os_boot,watchdog:same_os_boot,software:clean_shutdown_marker"
if [ "$reasons" = "$expected" ]; then
  row "BOOT のリセット要因" "初回起動・SIGKILL・SIGSTOP・systemctl restart" "power_on → watchdog → watchdog → software（印と OS の boot_id で判定）" "合格：$reasons"
else
  row "BOOT のリセット要因" "初回起動・SIGKILL・SIGSTOP・systemctl restart" "$expected" "不合格：$reasons"
fi

# ---- 正常終了：STOPPING=1 → 履歴を書き切って終わる
ex systemctl stop iot-gw
if [ "$(prop ActiveState)" = inactive ] && [ "$(prop Result)" = success ] \
   && has_log "event=stopped"; then
  row "正常終了" "systemctl stop（SIGTERM）" "STOPPING=1、履歴と mqtt-out を送り切って終わる" "合格"
else
  row "正常終了" "systemctl stop" "Result=success" "不合格：$(prop Result)"
fi

{
  echo "| 障害 | 注入のしかた | 期待する対応 | 結果 |"
  echo "| --- | --- | --- | --- |"
  printf '%s\n' "${ROWS[@]}"
} > "$OUT"
cat "$OUT"
exit "$FAILED"
