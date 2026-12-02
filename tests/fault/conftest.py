"""障害注入（Phase 6）の共通部品。結合テストの部品（iot-gw の起動・観測）をそのまま使う。"""

from integration.conftest import broker, gateway_factory  # noqa: F401（pytest の fixture として使う）
