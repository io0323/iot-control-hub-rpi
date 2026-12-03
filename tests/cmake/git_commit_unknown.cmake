# .git の無いディレクトリでは GitCommit.cmake が "unknown" を書く
file(MAKE_DIRECTORY "${WORK_DIR}")
set(out "${WORK_DIR}/gw_git_commit.h")
execute_process(
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${WORK_DIR} -DTEMPLATE=${TEMPLATE} -DOUTPUT=${out} -P ${SCRIPT}
  RESULT_VARIABLE result)
file(READ "${out}" text)
if(NOT result EQUAL 0 OR NOT text MATCHES "kGitCommit = \"unknown\"")
  message(FATAL_ERROR "unknown にならない: ${text}")
endif()
