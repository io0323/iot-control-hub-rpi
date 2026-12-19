#include "app/QueueStats.h"

namespace gw::app {

std::uint64_t inbound_lost(std::uint64_t inbound_timeouts, const UartIoStats& uart) {
  return inbound_timeouts + uart.evicted_telemetry;
}

std::uint64_t queue_dropped(std::uint64_t inbound_timeouts, const UartIoStats& uart,
                            const CoreRunnerStats& runner, const MqttTxStats& tx) {
  return inbound_lost(inbound_timeouts, uart) + runner.mqtt_dropped() +
         tx.dropped_telemetry_disconnected + tx.dropped_telemetry_before_connect + tx.dropped_held;
}

core::Json queue_stats(std::uint64_t inbound_timeouts, const UartIoStats& uart,
                       const CoreRunnerStats& runner) {
  return core::Json{{"inbound_dropped", inbound_timeouts},
                    {"inbound_evicted", uart.evicted_telemetry},
                    {"mqtt_out_dropped", runner.mqtt_dropped()},
                    {"history_dropped", runner.history_dropped},
                    {"heartbeat_skipped", runner.heartbeat_skipped}};
}

}  // namespace gw::app
