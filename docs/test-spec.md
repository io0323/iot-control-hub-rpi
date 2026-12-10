# テスト仕様（要件とテストの対応）

要件定義・基本設計書の FR-01〜15 と NFR-01〜10 を、確かめるテストに紐付けた表（Phase 9：共通仕様 v0.2.7 の追随の時点）。
テストの種類と動かし方：

| 種類 | 置き場所 | コマンド | CI のジョブ |
| --- | --- | --- | --- |
| 単体（GoogleTest） | `tests/unit/test_*.cpp` | `make test` | build-test・macos・arm64・sanitizers・coverage |
| ゴールデン照合 | `tests/golden/test_golden.cpp` | `make golden` | build-test ほか |
| 対応表の照合 | `tools/check_tables.py` | `make tables` | contract |
| 契約テスト | iotspec-contract `--role gw-01` | `make contract` | contract |
| 結合テスト（pytest） | `tests/integration/test_*.py` | `make integration` | integration |
| 障害注入（pytest） | `tests/fault/test_faults.py` | `make fault` | fault-injection |
| 障害注入（systemd） | `scripts/fault-systemd.sh` | `make fault-systemd` | fault-injection |
| 負荷試験 | `tools/loadgen`・`tests/load/test_load.py` | `make load`（`LOAD_SECONDS`） | load（PR は5分、週次・手動は1時間） |

表の「テスト」は `ファイル: テスト名`。単体テストは `スイート.テスト名`。

## 機能要件

| 要件 | 内容 | テスト |
| --- | --- | --- |
| FR-01 | デバイス登録（静的・state による自動） | unit/test_device.cpp: DeviceRegistry.StaticAndAutoRegistration、DeviceRegistry.BridgedChildIsUnknownWhileBridgeIsOffline<br>unit/test_ingest.cpp: DevicesConfig.ProfileReferencesAndInlineDevices、DevicesConfig.ErrorsAreReported<br>unit/test_core_mqtt.cpp: CoreMqttTest.StateRegistersDeviceAndTelemetryUpdatesLatestValue<br>integration/test_ingest_liveness.py: test_standin_is_registered_and_goes_offline_on_lwt<br>integration/test_work02.py: test_work02_host_is_registered_and_goes_offline_on_kill（作品02 v0.1.2。temp_aux・humidity_aux を含む7チャネル、v0.2.5 #53） |
| FR-02 | UART 取り込みと `mcu-c-01` 名義の転送 | golden/test_golden.cpp: Golden.MatchesReferenceImplementation（35件）、GoldenSet.HasAllThirtyFiveFilesOfV022<br>unit/test_uart_bridge.cpp: BridgeTest.*（13件）<br>unit/test_frames.cpp・test_cobs_crc.cpp: FrameCodec.*、Cobs.*、Crc16.CheckValue<br>契約テスト（gw-01 の UART→MQTT の各チェック） |
| FR-03 | MQTT 取り込みとスキーマ検証 | unit/test_schema.cpp: Schema.EveryValidSamplePasses、Schema.EveryInvalidSampleIsRejected、Schema.ReasonsAndKind<br>unit/test_ingest.cpp: MqttIngest.ValidMessagesArePushedAndOthersCounted、MqttIngest.Subscriptions<br>unit/test_quality.cpp: QualityVectors.*（iotspec のベクタ）<br>integration/test_ingest_liveness.py: test_duplicate_and_gap_are_counted<br>BOOT の platform_reason の受け流し（v0.2.5 #52：検証で通し、履歴の events.payload にそのまま残す）：Schema.EveryValidSamplePasses・EveryInvalidSampleIsRejected（samples の event__boot_platform_reason*）、integration/test_work02.py: test_work02_host_is_registered_and_goes_offline_on_kill（作品02 の "HOST"）、test_boot_with_platform_reason_is_accepted_and_kept_in_history（samples と同じ形の BOOT を直接発行）<br>fault/test_faults.py: test_invalid_and_corrupt_messages_are_counted_and_logs_suppressed |
| FR-04 | 生存監視（online／suspect／offline と event） | unit/test_device.cpp: LivenessMonitor.*（3件）<br>unit/test_core.cpp: CoreTest.OfflineThreeSecondsAfterLastFrameThenOnlineOnState、CoreTest.NoOfflineBeforeFirstStateAndOnLinkDown<br>unit/test_core_mqtt.cpp: CoreMqttTest.StaleMakesSuspectThenLwtMakesOfflineWithEvent<br>fault/test_faults.py: test_uart_unplug_marks_offline_and_replug_recovers、test_unresponsive_device_times_out_then_offline_fails_immediately<br>UART デバイスを STATE で online に戻す（v0.2.6 #56、Phase 8）：unit/test_core.cpp: CoreRecoveryTest.*（5件：GET_STATUS → STATE まで offline → online の state → DEVICE_ONLINE、断の間の再起動、使い切ったら次の有効なフレームで求め直す、壊れたフレームでは動かない、UartLinkDown）、CoreTest.OfflineThreeSecondsAfterLastFrameThenOnlineOnState（state → DEVICE_ONLINE の順）<br>integration/test_uart_recovery.py: test_uart_outage_recovers_via_get_status_then_state<br>契約テスト uart_recovery_get_status・startup_heartbeat_get_status |
| FR-05 | 再接続（指数バックオフ 1〜30秒） | unit/test_uart_io.cpp: UartIo.RetriesOpenUntilStopped、UartIo.ReconnectReopensAnOpenPortImmediately、UartIo.ReconnectCutsTheBackoffShort<br>unit/test_mqtt_tx.cpp: MqttTxTest.HoldsWhileDisconnectedAndFlushesOnReconnect<br>fault/test_faults.py: test_broker_outage_keeps_uart_control_and_recovers、test_uart_unplug_marks_offline_and_replug_recovers |
| FR-06 | 自己監視（10秒ごとの gw-01 telemetry、しきい値はルールの入力） | unit/test_ops.cpp: Supervisor.WatchdogOnlyWhileCoreLoopIsHealthyAndSysmonSamples、HostResourceMonitor.HighOnTheWayUpNormalBelowWarningMinusMargin、ProcfsSysInfo.ReadsAFixtureRoot<br>unit/test_core_rules.cpp: CoreRulesTest.SysmonPublishesGwTelemetryHostResourceEventsAndFeedsRules、CoreRulesTest.SysmonThresholdsComeFromConfig<br>unit/test_config.cpp: GatewayConfig.Sysmon |
| FR-07 | ルールエンジンと SIGHUP の再読込 | unit/test_rule_engine.cpp: RuleEngine.*（13件）<br>unit/test_config.cpp: RulesConfig.*<br>unit/test_core_rules.cpp: CoreRulesTest.ReloadClearsActiveRulesAndSwapsAllThree、ReloadKeepsUnchangedRulesAndTheirHold、ReloadKeepsPendingProgress<br>integration/test_rules_mode.py: test_high_temperature_sends_cooling_command_and_renews、test_sighup_reloads_rules_and_keeps_old_on_failure<br>fault-systemd: 再読込（systemctl reload） |
| FR-08 | アクション（指令・モード・通知・再接続） | unit/test_core_rules.cpp: CoreRulesTest.CoolingFiresAfterTenSecondsHoldsRenewsAndReleases、ReconnectAskedForOwnConnectionsOnly、AlertReturnsToNormalWhenItsRuleClears<br>integration/test_rules_mode.py: test_offline_triggers_reconnect_and_notify、test_sustained_heat_enters_emergency_rejects_schedule_and_approval_restores |
| FR-09 | 指令管理（状態遷移・2秒×3回の再送・リース更新） | unit/test_command_manager.cpp: CommandManagerTest.*<br>unit/test_core_rules.cpp: CoreRulesTest.CoolingFiresAfterTenSecondsHoldsRenewsAndReleases、StaleStopsRenewalAndFreshValueResumes<br>integration/test_command_request.py: test_request_flow_rejection_and_unresponsive_device<br>integration/test_rules_mode.py: test_stale_value_stops_lease_renewal<br>fault/test_faults.py: test_unresponsive_device_times_out_then_offline_fails_immediately<br>cmd の期限（v0.2.7 #60・#63、Phase 9）：unit/test_command_manager.cpp: CommandManagerTest.MqttResendsAtTwoSecondBoundaryThreeTimesThenTimesOutAtTwelveSeconds（expires_at＝最初の送信＋10秒で再送も同じ、12秒より前に TIMED_OUT を出さない）、MqttAckBeforeTwelveSecondsIsUsed、UartCmdHasNoExpiresAtAndTimesOutAtEightSeconds、KeepRenewsEveryThirdOfLeaseWithNewCmdId（送り直しは新しい expires_at）<br>unit/test_core_requests.cpp: CoreRequestTest.TimeoutIsFailedTargetOfflineWithCommandFailed（failed は12秒の後）<br>integration/test_command_request.py: test_request_flow_rejection_and_unresponsive_device（expires_at が再送でも同じ）<br>契約テスト cmd_expires_at<br>時刻の作り方（結合テスト F2、Phase 10）：unit/test_command_manager.cpp: CommandManagerTest.MqttCmdTsExpiresAtAndTimedOutComeFromOneSystemReading（cmd の ts＝expires_at−10秒、ちょうど12秒・1ms 前）、MqttTimedOutWaitsAgainWhenSystemClockMovedBackAfterSending（system が後ろへ動いたら待ち直す。期限の1ms 前・ちょうど）、MqttTimedOutWhenSystemClockMovedForwardAfterSending（前へ動いても steady の12秒より早くしない）、MqttAckWhileWaitingAgainForSystemClockIsUsed<br>unit/test_core_requests.cpp: CoreRequestTest.FailedAckTsIsNotBeforeExpiresAtPlusMarginWhenSystemClockMovesBack（failed の request/ack・COMMAND_FAILED の ts）<br>integration/test_cmd_timeout_ts.py: test_timed_out_failed_ts_is_at_least_twelve_seconds_after_first_cmd（50回、failed の ts − 最初の cmd の ts ≥ 12.000秒） |
| FR-10 | 要求の受付（許可リスト・優先度・結果の返信） | unit/test_core_requests.cpp: CoreRequestTest.*（13件）<br>unit/test_config.cpp: RequestsConfig.*<br>integration/test_command_request.py: test_app_request_reaches_mcu_c_01_fan_and_returns_done、test_set_actuator_and_release_on_mcu_cpp_01<br>integration/test_history_gwctl.py: test_request_id_is_remembered_across_restart<br>契約テスト（request → request/ack） |
| FR-11 | 調停（safety ＞ manual ＞ auto ＞ schedule） | unit/test_arbiter.cpp: Arbiter.*（9件、16通りの組み合わせを含む）<br>unit/test_core_requests.cpp: CoreRequestTest.LowerPriorityIsRejected、ReleaseHandsOverToTheWaitingSchedule、LeaseExpiryHandsOverWithoutRelease<br>unit/test_core_rules.cpp: CoreRulesTest.RenewalDoesNotOverwriteHigherPriorityControl<br>integration/test_history_gwctl.py: test_gwctl_cmd_beats_the_auto_rule |
| FR-12 | システムモード | unit/test_core_rules.cpp: CoreRulesTest.EmergencyRejectsScheduleAndNeedsRecoveryAndApproval、AutoRulesStopInEmergencyAndResumeAfterApproval、AlertReturnsToNormalWhenItsRuleClears<br>書き込み失敗の ALERT（#59・#60）：CoreRulesTest.History*（3件）、RuleClearStaysInAlertWhileHistoryIsFailing、QueueOverflowDoesNotEnterAlert、unit/test_history.cpp: HistoryWorker.ReportsFailureAndRecoveryUntilAccepted<br>unit/test_core_history.cpp: CoreHistoryTest.RestoredEmergency*（3件）<br>integration/test_rules_mode.py: test_sustained_heat_enters_emergency_rejects_schedule_and_approval_restores<br>integration/test_history_gwctl.py: test_gwctl_approve_returns_from_emergency、test_emergency_survives_restart |
| FR-13 | 履歴（SQLite、90日） | unit/test_history.cpp: HistoryStore.*、HistoryBatcher.*、RetryBuffer.*、HistoryWorker.*<br>unit/test_core_history.cpp: CoreHistoryTest.RecordsEventsDevicesRulesCommandsRequestsAndModes、HistoryDroppedPublishesDataDropped<br>integration/test_history_gwctl.py: test_request_id_is_remembered_across_restart<br>fault-systemd: 異常終了（履歴が残る）・DB 書き込み失敗・ディスク満杯 |
| FR-14 | 状態公開（gw-01/state、retain） | unit/test_core.cpp: CoreTest.GwStateOnEveryConnectAndLwtDoesNotAdvanceSeq<br>unit/test_core_rules.cpp（mode の反映）<br>fault/test_faults.py: test_broker_outage_keeps_uart_control_and_recovers（復帰時の再公開）<br>契約テスト（gw-01 の state・LWT）<br>gw-01 の BOOT とリセット要因（共通仕様 第6章・v0.2.5 #51、Phase 7）：unit/test_boot.cpp: ResetReason.*（5件、対応表の全6行）、BootRecordTest.*（3件）、CoreBoot.FirstConnectPublishesStateThenBootOnce<br>integration/test_gw_boot.py: test_gw_publishes_state_then_boot_with_reset_reason（state→BOOT の順・スキーマ適合・power_on → 正常停止後は software）<br>fault-systemd: BOOT のリセット要因（初回 power_on・SIGKILL と SIGSTOP は watchdog・restart は software） |
| FR-15 | 管理コマンド（gwctl） | unit/test_admin.cpp: AdminRequest.Parse、AdminServer.*<br>unit/test_core_history.cpp: CoreHistoryTest.AdminDevicesRulesStatsAndErrors、GwctlManualCommandBeatsTheAutoRule、GwctlDiagSendsGetDiagAsAnInternalCommand<br>integration/test_history_gwctl.py: test_gwctl_*（3件）<br>版と git のコミット：ctest の Version.*（2件）、test_gwctl_cmd_beats_the_auto_rule（起動ログと stats が同じ）<br>fault-systemd: 管理ソケット（RuntimeDirectory） |

## 非機能要件

| 要件 | 内容 | テスト | 紐付かない部分と、いつ確かめるか |
| --- | --- | --- | --- |
| NFR-01 | 毎秒100件で、受信から指令送信までの p99 ≤ 100ms | load/test_load.py: test_nfr01_nfr02_nfr03（前半：毎秒100件・60秒。`event=mqtt_in` → `event=rule_fired ... trigger_msg_id` → `event=cmd_issued` → `event=mqtt_out kind=cmd` のログで結ぶ） | Raspberry Pi 5 での値は実機フェーズ |
| NFR-02 | 毎秒200件を1時間処理してキューが満杯にならない | load/test_load.py: test_nfr01_nfr02_nfr03（後半：毎秒200件・`LOAD_SECONDS`。gwctl stats の破棄数が0）。CI の PR は5分、週次・手動は1時間 | 実機での1時間は実機フェーズ |
| NFR-03 | RSS 64MB 以内、通常負荷で CPU 10% 以内（Pi 5） | load/test_load.py: test_nfr01_nfr02_nfr03（/proc の RSS と CPU を参考値として記録、合否には使わない） | 判定は Raspberry Pi 5 の実測（実機フェーズ） |
| NFR-04 | 異常終了から5秒以内に再起動、確定した履歴を失わない | fault-systemd: 異常終了（SIGKILL、Restart=on-failure・RestartSec=2s）・異常終了後の復元<br>integration/test_history_gwctl.py: test_request_id_is_remembered_across_restart、test_emergency_survives_restart<br>unit/test_history.cpp: HistoryStore.RestoreClosesUnfinishedCommandsAndReturnsTheLastHour | — |
| NFR-05 | TSan・ASan・UBSan で警告なし | CI sanitizers（asan-ubsan・tsan で ctest 全件） | 結合テストはサニタイザなしのビルドで動かす |
| NFR-06 | 起動から処理開始まで3秒以内、設定の誤りは理由を出して終了 | fault-systemd: 起動（READY=1 までの時間）<br>unit/test_ops.cpp: Supervisor.ReadyWhenSubscribedBeforeTheFallback<br>integration/test_security_startup.py: test_config_error_exits_with_code_2_and_reason<br>unit/test_config.cpp: *.ErrorsListEveryProblem | — |
| NFR-07 | 専用ユーザー（dialout のみ）、MQTT の認証と ACL、作品04 は cmd を出せない | fault-systemd: 起動（user=iotgw、補助グループ dialout、LoadCredential）<br>integration/test_security_startup.py: test_app_01_cannot_publish_cmd_but_can_publish_request | 実機の /dev/ttyAMA0 の権限は実機フェーズ |
| NFR-08 | 構造化ログ、msg_id／cmd_id で追跡 | load/test_load.py（ログだけで受信から送信までを結ぶ）<br>unit/test_core_rules.cpp（`trigger_msg_id`） | journald への出力は fault-systemd（`journalctl -u iot-gw`）で確認 |
| NFR-09 | core の行カバレッジ 80% 以上、clang-tidy 警告ゼロ | CI coverage（gcovr）・lint | — |
| NFR-10 | x86_64 と aarch64 でビルド。Pi 固有は自己監視の入力元だけ | CI build-test（x86_64）・arm64（aarch64、ネイティブ）・macos<br>unit/test_ops.cpp: ProcfsSysInfo.ReadsAFixtureRoot（Pi 固有の読み取りは ProcfsSysInfo だけ） | 設計の「クロスビルド」は aarch64 のネイティブビルドで代える |

## 障害注入（基本設計 第8章「障害と対応」）

| 障害 | テスト |
| --- | --- |
| ブローカー停止 | fault/test_faults.py: test_broker_outage_keeps_uart_control_and_recovers |
| UART の抜き差し | fault/test_faults.py: test_uart_unplug_marks_offline_and_replug_recovers |
| デバイス無応答 | fault/test_faults.py: test_unresponsive_device_times_out_then_offline_fails_immediately |
| 不正・破損メッセージ | fault/test_faults.py: test_invalid_and_corrupt_messages_are_counted_and_logs_suppressed |
| キュー満杯 | fault/test_faults.py: test_queue_full_drops_and_reports_and_keeps_running |
| DB 書き込み失敗・ディスク満杯 | fault-systemd: DB 書き込み失敗・ディスク満杯（保持・再試行、ALERT に入り、回復で NORMAL に戻る） |
| ハングアップ | fault-systemd: ハングアップ（SIGSTOP → WatchdogSec） |
| 異常終了 | fault-systemd: 異常終了（SIGKILL） |
