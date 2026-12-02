#!/bin/sh
# 実機（Raspberry Pi OS）に iot-gw を入れる（README「実機に入れる」）。root で実行する。
#   cmake --preset release -B build/release && cmake --build build/release
#   sudo scripts/install.sh build/release
# 既にある /etc/iot-gw の設定と資格情報は上書きしない。
set -eu
BUILD_DIR=${1:?ビルドディレクトリを指定する（例：build/release）}
ROOT=$(cd "$(dirname "$0")/.." && pwd)

cmake --install "$BUILD_DIR" --prefix /usr/local
install -D -m 0644 "$ROOT/deploy/systemd/iot-gw.sysusers" /usr/lib/sysusers.d/iot-gw.conf
install -D -m 0644 "$ROOT/deploy/systemd/iot-gw.tmpfiles" /usr/lib/tmpfiles.d/iot-gw.conf
install -D -m 0644 "$ROOT/deploy/systemd/iot-gw.service" /etc/systemd/system/iot-gw.service
systemd-sysusers /usr/lib/sysusers.d/iot-gw.conf
systemd-tmpfiles --create /usr/lib/tmpfiles.d/iot-gw.conf
for f in gateway devices requests rules; do
  [ -e "/etc/iot-gw/$f.yaml" ] || install -m 0644 "$ROOT/deploy/etc/iot-gw/$f.yaml" "/etc/iot-gw/$f.yaml"
done
if [ ! -e /etc/iot-gw/credentials/mqtt_password ]; then
  echo "注意：/etc/iot-gw/credentials/mqtt_password（gw-01 の MQTT のパスワード、0600）を置くこと" >&2
fi
systemctl daemon-reload
systemctl enable iot-gw.service
echo "入れた。起動：systemctl start iot-gw ／ 状態：systemctl status iot-gw ／ ログ：journalctl -u iot-gw"
