include(GoogleTest)

add_library(gw_test_support INTERFACE)
target_compile_definitions(gw_test_support INTERFACE
  GW_IOTSPEC_DIR="${IOTSPEC_SOURCE_DIR}"
  GW_PROFILES_DIR="${IOTSPEC_SOURCE_DIR}/profiles"
  GW_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
  GW_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)

add_executable(gw_unit_tests
  unit/test_admin.cpp
  unit/test_arbiter.cpp
  unit/test_boot.cpp
  unit/test_bounded_queue.cpp
  unit/test_clock_ids.cpp
  unit/test_cobs_crc.cpp
  unit/test_command_manager.cpp
  unit/test_config.cpp
  unit/test_core.cpp
  unit/test_core_history.cpp
  unit/test_core_mqtt.cpp
  unit/test_core_requests.cpp
  unit/test_core_rules.cpp
  unit/test_core_runner.cpp
  unit/test_device.cpp
  unit/test_frames.cpp
  unit/test_history.cpp
  unit/test_ingest.cpp
  unit/test_mqtt_tx.cpp
  unit/test_ops.cpp
  unit/test_profile.cpp
  unit/test_quality.cpp
  unit/test_rule_engine.cpp
  unit/test_schema.cpp
  unit/test_serial_port.cpp
  unit/test_timer_service.cpp
  unit/test_token_bucket.cpp
  unit/test_uart_bridge.cpp
  unit/test_uart_io.cpp
)
target_link_libraries(gw_unit_tests PRIVATE gw_app gw_test_support gw_options GTest::gtest_main)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_link_libraries(gw_unit_tests PRIVATE util)  # openpty
endif()
gtest_discover_tests(gw_unit_tests DISCOVERY_TIMEOUT 60 PROPERTIES LABELS unit)

# ゴールデン照合（詳細設計書 第8章の1段目）：ゴールデンのファイルごとに1件
add_executable(gw_golden_tests golden/test_golden.cpp)
target_link_libraries(gw_golden_tests PRIVATE gw_core gw_test_support gw_options GTest::gtest_main)
gtest_discover_tests(gw_golden_tests DISCOVERY_TIMEOUT 60 PROPERTIES LABELS golden)

# 版と git のコミットの埋め込み
add_test(NAME Version.GwctlReportsVersionAndCommit COMMAND gwctl --version)
set_tests_properties(Version.GwctlReportsVersionAndCommit PROPERTIES LABELS unit
  PASS_REGULAR_EXPRESSION "^gwctl ${PROJECT_VERSION} \\([^ )]+\\)")
add_test(NAME Version.CommitIsUnknownWithoutGit COMMAND ${CMAKE_COMMAND}
  -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/no_git
  -DTEMPLATE=${PROJECT_SOURCE_DIR}/src/app/gw_git_commit.h.in
  -DSCRIPT=${PROJECT_SOURCE_DIR}/cmake/GitCommit.cmake
  -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/git_commit_unknown.cmake)
set_tests_properties(Version.CommitIsUnknownWithoutGit PROPERTIES LABELS unit)
