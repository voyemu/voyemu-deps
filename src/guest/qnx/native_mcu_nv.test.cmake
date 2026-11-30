# Run each phase with a fresh rpcd address space and the same machine-local data directory.
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
string(APPEND STORAGE "-${nonce}")
file(MAKE_DIRECTORY "${STORAGE}/data" "${STORAGE}/voyemu-mcu")
file(CHMOD "${STORAGE}/data" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE
     GROUP_READ GROUP_WRITE GROUP_EXECUTE WORLD_READ WORLD_WRITE WORLD_EXECUTE)
file(CHMOD "${STORAGE}/voyemu-mcu" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
foreach(phase read-absent write-classic read-classic write-minimal read-minimal
              bad-oem-parity read-minimal write-failure read-minimal
              fixture-short read-absent fixture-long read-absent fixture-parity read-absent)
    execute_process(COMMAND "${BINARY}" "${phase}" WORKING_DIRECTORY "${STORAGE}"
                    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT result EQUAL 0)
        file(REMOVE_RECURSE "${STORAGE}")
        message(FATAL_ERROR "MCU NV ${phase} failed (${result}): ${output}${error}")
    endif()
endforeach()
file(REMOVE_RECURSE "${STORAGE}")
