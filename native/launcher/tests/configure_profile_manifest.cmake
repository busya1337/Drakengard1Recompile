file(REMOVE_RECURSE "${LAUNCHER_BINARY}")
set(_valid_binary "${LAUNCHER_BINARY}/valid")
execute_process(
  COMMAND "${CMAKE_COMMAND}" -S "${LAUNCHER_SOURCE}" -B "${_valid_binary}"
          "-DDRAKENGARD_PROFILE_MANIFEST=${VALID_MANIFEST}"
  RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "Valid profile configure failed:\n${output}\n${error}")
endif()
file(READ "${_valid_binary}/ExpectedHashes.h" header)
string(REPEAT "[0-9a-f]" 64 hash_pattern)
foreach(_name IN ITEMS ExpectedElf ExpectedIso ExpectedBios ExpectedBootPlan ExpectedHardware ExpectedMec)
  if(NOT header MATCHES "${_name}\\[\\]=\"${hash_pattern}\"")
    message(FATAL_ERROR "Generated header has missing/invalid ${_name}")
  endif()
endforeach()
string(REGEX MATCHALL "${hash_pattern}" hashes "${header}")
list(LENGTH hashes hash_count)
if(NOT hash_count EQUAL 6)
  message(FATAL_ERROR "Generated header contains ${hash_count} hashes, expected exactly six")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -S "${LAUNCHER_SOURCE}" -B "${LAUNCHER_BINARY}/missing"
          "-DDRAKENGARD_PROFILE_MANIFEST=${LAUNCHER_BINARY}/missing.json"
  RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(result EQUAL 0)
  message(FATAL_ERROR "Configure unexpectedly accepted a missing manifest")
endif()

file(WRITE "${LAUNCHER_BINARY}/malformed.json" "{\"schema\":1,\"profile\":\"SLES-52322-1.01\",\"sha256\":{\"elf\":\"bad\"}}")
execute_process(
  COMMAND "${CMAKE_COMMAND}" -S "${LAUNCHER_SOURCE}" -B "${LAUNCHER_BINARY}/malformed"
          "-DDRAKENGARD_PROFILE_MANIFEST=${LAUNCHER_BINARY}/malformed.json"
  RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(result EQUAL 0)
  message(FATAL_ERROR "Configure unexpectedly accepted an incomplete manifest")
endif()

file(WRITE "${LAUNCHER_BINARY}/malformed-json.json" "{\"schema\":")
execute_process(
  COMMAND "${CMAKE_COMMAND}" -S "${LAUNCHER_SOURCE}" -B "${LAUNCHER_BINARY}/malformed-json"
          "-DDRAKENGARD_PROFILE_MANIFEST=${LAUNCHER_BINARY}/malformed-json.json"
  RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(result EQUAL 0)
  message(FATAL_ERROR "Configure unexpectedly accepted malformed JSON")
endif()
