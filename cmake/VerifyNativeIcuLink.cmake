# Installable native language builds use the linked ICU data, without an ICU runtime search.
if(WIN32)
  execute_process(COMMAND "${CANARY_BINARY_READER}" /dump /dependents "${CANARY_NATIVE_BINARY}"
    RESULT_VARIABLE read_status OUTPUT_VARIABLE imports ERROR_VARIABLE read_error)
  string(TOLOWER "${imports}" imports)
  set(dynamic_icu "[ \t]icu(uc|in|dt)[a-z0-9._-]*\\.dll")
else()
  execute_process(COMMAND "${CANARY_BINARY_READER}" -d "${CANARY_NATIVE_BINARY}"
    RESULT_VARIABLE read_status OUTPUT_VARIABLE imports ERROR_VARIABLE read_error)
  set(dynamic_icu "NEEDED[^\n]*libicu[a-z0-9._-]*\\.so")
endif()
if(NOT read_status STREQUAL "0")
  message(FATAL_ERROR "Could not verify the ICU dependencies of the native binary: ${read_error}")
endif()
if(imports MATCHES "${dynamic_icu}")
  message(FATAL_ERROR "Native Settings language requires ICU to be linked statically")
endif()
