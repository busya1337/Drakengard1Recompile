file(REMOVE_RECURSE "${LAUNCHER_BINARY}")
execute_process(
  COMMAND "${CMAKE_COMMAND}" -S "${LAUNCHER_SOURCE}" -B "${LAUNCHER_BINARY}"
          "-DDRAKENGARD_FINGERPRINT_ROOT=${NO_PRIVATE_ROOT}"
  RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "No-private configure failed:\n${output}\n${error}")
endif()
file(READ "${LAUNCHER_BINARY}/ExpectedHashes.h" header)
string(REPEAT "[0-9a-f]" 64 hash_pattern)
if(header MATCHES "${hash_pattern}")
  message(FATAL_ERROR "Generated expected hashes unexpectedly contain a complete fingerprint")
endif()
