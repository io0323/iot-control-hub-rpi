#!/bin/sh
# 負荷試験用の Mosquitto の設定を作る（open-questions #51）。make load がホストで呼ぶ。
#   scripts/gen-load-passwd.sh <iot-common-spec の deploy/mosquitto> <出力先> <load ユーザーの数>
# 共通仕様の mosquitto.conf と acl をそのまま写し、パスワードに load-01〜load-NN を足す
# （ACL のパターン %u で、各 load-NN は自分のトピックにだけ書ける）。
set -eu
SRC=$1
OUT=$2
COUNT=$3
PASSWORD="${IOTSPEC_MQTT_PASSWORD:-iotspec-dev}"
USERS="mcu-c-01 mcu-cpp-01 gw-01 app-01 observer"
i=1
while [ "$i" -le "$COUNT" ]; do
  USERS="$USERS $(printf 'load-%02d' "$i")"
  i=$((i + 1))
done
mkdir -p "$OUT"
cp "$SRC/mosquitto.conf" "$SRC/acl" "$OUT/"
: > "$OUT/passwd"
docker run --rm --user "$(id -u):$(id -g)" -v "$OUT:/work" -e "USERS=$USERS" -e "PASSWORD=$PASSWORD" \
  eclipse-mosquitto:2 sh -c 'for u in $USERS; do mosquitto_passwd -b /work/passwd "$u" "$PASSWORD"; done'
chmod 0644 "$OUT/passwd"
echo "作成: $OUT（ユーザー：共通仕様の5つと load-01〜load-$(printf '%02d' "$COUNT")）"
