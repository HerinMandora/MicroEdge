# Run the user-facing replay twice, including both archives and the final flush.
file(REMOVE_RECURSE "${OUT}/first" "${OUT}/second")
foreach(run first second)
  execute_process(COMMAND "${APP}" --replay "${DATA}" --symbol BTC/USD --no-dashboard --out "${OUT}/${run}" COMMAND_ERROR_IS_FATAL ANY)
endforeach()
foreach(table indicators predictions evaluations scores)
  execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT}/first/${table}.csv" "${OUT}/second/${table}.csv" COMMAND_ERROR_IS_FATAL ANY)
endforeach()

