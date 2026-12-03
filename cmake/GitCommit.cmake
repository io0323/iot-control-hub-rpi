# ビルドのたびに git のコミット（git describe --tags --always --dirty）をヘッダに書く。中身が同じなら書き換えない。
#   cmake -DSOURCE_DIR=... -DTEMPLATE=... -DOUTPUT=... -P GitCommit.cmake
# git が無い・リポジトリでない・git が失敗したときは "unknown"。
set(GW_GIT_COMMIT "unknown")
find_program(GW_GIT_EXECUTABLE git)
# .git が無いソース（tar で配ったものなど）で、外側の別のリポジトリのコミットを拾わない
if(GW_GIT_EXECUTABLE AND EXISTS "${SOURCE_DIR}/.git")
  # 開発用コンテナでは所有者が違うので safe.directory が要る（scripts/lint.sh と同じ）
  execute_process(
    COMMAND ${GW_GIT_EXECUTABLE} -c safe.directory=* describe --tags --always --dirty
    WORKING_DIRECTORY "${SOURCE_DIR}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_QUIET
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(result EQUAL 0 AND NOT output STREQUAL "")
    set(GW_GIT_COMMIT "${output}")
  endif()
endif()
configure_file("${TEMPLATE}" "${OUTPUT}" @ONLY)
