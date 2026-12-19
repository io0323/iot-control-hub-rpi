# SQLite（cmake/Deps.cmake で取り込んだ amalgamation）。自分の警告は付けない
add_library(gw_sqlite3 STATIC ${sqlite3_SOURCE_DIR}/sqlite3.c)
target_include_directories(gw_sqlite3 SYSTEM PUBLIC ${sqlite3_SOURCE_DIR})
target_compile_definitions(gw_sqlite3 PRIVATE SQLITE_THREADSAFE=1 SQLITE_DQS=0
  SQLITE_OMIT_LOAD_EXTENSION=1 SQLITE_DEFAULT_WAL_SYNCHRONOUS=1)
target_link_libraries(gw_sqlite3 PRIVATE Threads::Threads)

# gw_core：OS 非依存（nlohmann/json と yaml-cpp だけを使う）
add_library(gw_core STATIC
  core/boot/ResetReason.cpp
  core/common/Clock.cpp
  core/common/Envelope.cpp
  core/common/Ids.cpp
  core/common/TimerService.cpp
  core/uart/Cobs.cpp
  core/uart/FrameCodec.cpp
  core/uart/Mapping.cpp
  core/uart/Profile.cpp
  core/uart/SeqExtender.cpp
  core/uart/UartBridge.cpp
  core/device/DeviceRegistry.cpp
  core/device/LivenessMonitor.cpp
  core/quality/Quality.cpp
  core/command/Arbiter.cpp
  core/command/CommandManager.cpp
  core/command/RequestHandler.cpp
  core/Core.cpp
  core/history/History.cpp
  core/CoreHistory.cpp
  core/CoreRules.cpp
  core/mode/SystemModeController.cpp
  core/rules/RuleEngine.cpp
  core/sysmon/HostResourceMonitor.cpp
)
target_include_directories(gw_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(gw_core PUBLIC nlohmann_json::nlohmann_json ${GW_YAML_TARGET} PRIVATE gw_options)

# gw_adapters：OS・外部ライブラリに触れる
add_library(gw_adapters STATIC
  adapters/admin/AdminServer.cpp
  adapters/config/DevicesConfig.cpp
  adapters/config/GatewayConfig.cpp
  adapters/config/RequestsConfig.cpp
  adapters/config/RulesConfig.cpp
  adapters/history/HistoryStore.cpp
  adapters/history/HistoryWorker.cpp
  adapters/mqtt/FakeMqttClient.cpp
  adapters/mqtt/MosquittoClient.cpp
  adapters/mqtt/MqttIngest.cpp
  adapters/mqtt/SchemaValidator.cpp
  adapters/platform/BootRecord.cpp
  adapters/platform/Notifier.cpp
  adapters/platform/SignalWatcher.cpp
  adapters/platform/SysInfo.cpp
  adapters/serial/SerialPort.cpp
)
target_include_directories(gw_adapters PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(gw_adapters PUBLIC gw_core ${GW_YAML_TARGET} PkgConfig::MOSQUITTO Threads::Threads gw_sqlite3
  PRIVATE gw_options spdlog::spdlog jsoncons)

# gw_app：スレッドの組み立て（main 以外はテストから使う）
configure_file(app/gw_version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/gw_version.h @ONLY)
# git のコミットはビルドのたびに調べる（変わったときだけ書き換える）
set(GW_GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
add_custom_target(gw_git_commit
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DTEMPLATE=${CMAKE_CURRENT_SOURCE_DIR}/app/gw_git_commit.h.in
    -DOUTPUT=${GW_GENERATED_DIR}/gw_git_commit.h
    -P ${PROJECT_SOURCE_DIR}/cmake/GitCommit.cmake
  BYPRODUCTS ${GW_GENERATED_DIR}/gw_git_commit.h
  VERBATIM)
add_library(gw_version INTERFACE)
target_include_directories(gw_version INTERFACE ${GW_GENERATED_DIR})
add_dependencies(gw_version gw_git_commit)
add_library(gw_app STATIC
  app/CoreRunner.cpp
  app/MqttTxWorker.cpp
  app/QueueStats.cpp
  app/Supervisor.cpp
  app/UartIo.cpp
)
target_include_directories(gw_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(gw_app PUBLIC gw_adapters spdlog::spdlog PRIVATE gw_options)

add_executable(iot-gw app/main.cpp)
target_link_libraries(iot-gw PRIVATE gw_app gw_version gw_options)
