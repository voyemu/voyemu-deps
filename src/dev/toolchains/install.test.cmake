# Runs src/dev/toolchains/install.cmake against a private root with local file:// archives: a wrapped
# archive loses its top-level directory, an unwrapped one keeps its layout, a file pin lands at its
# name, a repeated run downloads nothing and a SHA-256 mismatch installs nothing. The wrapper
# pinned-download.cmake of shell and PowerShell steps downloads a pin, refuses a mismatch and leaves the
# check of an empty SHA-256 to its caller.
# Usage: cmake -DWORK=<empty directory> -P src/dev/toolchains/install.test.cmake
cmake_minimum_required(VERSION 3.19)

get_filename_component(source_root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
if(NOT WORK)
    message(FATAL_ERROR "WORK is required")
endif()
file(REMOVE_RECURSE "${WORK}")
set(root "${WORK}/root")
file(MAKE_DIRECTORY "${root}/src/app" "${root}/src/dev/toolchains" "${WORK}/inputs")
foreach(script install.cmake download.cmake pinned-download.cmake)
    configure_file("${source_root}/src/dev/toolchains/${script}" "${root}/src/dev/toolchains/${script}"
                   COPYONLY)
endforeach()

# A wrapped archive: one top-level directory with bin/zig inside.
file(MAKE_DIRECTORY "${WORK}/inputs/wrapped/zig-wrapper/bin")
file(WRITE "${WORK}/inputs/wrapped/zig-wrapper/bin/zig" "zig\n")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${WORK}/inputs/zig.tar.gz" --format=gnutar
                        zig-wrapper WORKING_DIRECTORY "${WORK}/inputs/wrapped" COMMAND_ERROR_IS_FATAL ANY)
# An unwrapped archive: the ninja binary alone.
file(MAKE_DIRECTORY "${WORK}/inputs/plain")
file(WRITE "${WORK}/inputs/plain/ninja" "ninja\n")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${WORK}/inputs/ninja.zip" --format=zip ninja
                        WORKING_DIRECTORY "${WORK}/inputs/plain" COMMAND_ERROR_IS_FATAL ANY)
file(WRITE "${WORK}/inputs/checkstyle.jar" "jar\n")

foreach(name zig.tar.gz ninja.zip checkstyle.jar)
    file(SHA256 "${WORK}/inputs/${name}" sha_${name})
endforeach()

if(CMAKE_HOST_WIN32)
    set(build windowsBuild)
elseif(CMAKE_HOST_APPLE)
    set(build macosBuild)
else()
    set(build linuxBuild)
endif()

function(write_pins zig_sha)
    set(url "file://${WORK}/inputs")
    file(WRITE "${root}/src/app/toolchain.json" "{\"developerTools\":{\"${build}\":{
\"zig\":{\"directory\":\".local/toolchains/zig\",\"url\":\"${url}/zig.tar.gz\",\"sha256\":\"${zig_sha}\"},
\"ninja\":{\"directory\":\".local/toolchains/ninja\",\"url\":\"${url}/ninja.zip\",\"sha256\":\"${sha_ninja.zip}\"}},
\"checkstyle\":{\"directory\":\".local/toolchains/checkstyle\",\"jar\":\"checkstyle.jar\",
\"url\":\"${url}/checkstyle.jar\",\"sha256\":\"${sha_checkstyle.jar}\"}}}\n")
endfunction()

function(install expect_success)
    execute_process(COMMAND "${CMAKE_COMMAND}" -DTOOLS=zig,ninja,checkstyle
                            -P "${root}/src/dev/toolchains/install.cmake"
                    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(expect_success AND NOT result EQUAL 0)
        message(FATAL_ERROR "Installation failed: ${output}${error}")
    elseif(NOT expect_success AND result EQUAL 0)
        message(FATAL_ERROR "Installation accepted a mismatched pin: ${output}")
    endif()
    set(log "${output}${error}" PARENT_SCOPE)
endfunction()

function(expect_file path content)
    if(NOT EXISTS "${root}/${path}")
        message(FATAL_ERROR "Missing ${path}")
    endif()
    file(READ "${root}/${path}" actual)
    if(NOT actual STREQUAL content)
        message(FATAL_ERROR "${path} differs")
    endif()
endfunction()

# A mismatched pin installs nothing and keeps no partial download.
write_pins("0000000000000000000000000000000000000000000000000000000000000000")
install(FALSE)
if(EXISTS "${root}/.local/toolchains/zig")
    message(FATAL_ERROR "A mismatched archive was installed")
endif()
file(GLOB partial "${root}/.local/toolchains/downloads/*.partial")
if(partial)
    message(FATAL_ERROR "A partial download was kept: ${partial}")
endif()

write_pins("${sha_zig.tar.gz}")
install(TRUE)
expect_file(.local/toolchains/zig/bin/zig "zig\n")
expect_file(.local/toolchains/ninja/ninja "ninja\n")
expect_file(.local/toolchains/checkstyle/checkstyle.jar "jar\n")
if(EXISTS "${root}/.local/toolchains/zig/zig-wrapper")
    message(FATAL_ERROR "The wrapper directory was kept")
endif()

# A repeated run finds every pin installed.
install(TRUE)
if(log MATCHES "Downloading|Installed")
    message(FATAL_ERROR "A repeated run installed again: ${log}")
endif()
function(download sha file expect_success)
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DURL=file://${WORK}/inputs/checkstyle.jar"
                            "-DSHA256=${sha}" "-DFILE=${file}"
                            -P "${root}/src/dev/toolchains/pinned-download.cmake"
                    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(expect_success AND NOT result EQUAL 0)
        message(FATAL_ERROR "Pinned download failed: ${output}${error}")
    elseif(NOT expect_success AND (result EQUAL 0 OR EXISTS "${file}"))
        message(FATAL_ERROR "Pinned download accepted a mismatched pin: ${output}")
    endif()
endfunction()

download("0000000000000000000000000000000000000000000000000000000000000000" "${WORK}/fetched/bad.jar" FALSE)
download("${sha_checkstyle.jar}" "${WORK}/fetched/pinned.jar" TRUE)
download("" "${WORK}/fetched/unchecked.jar" TRUE)
foreach(name pinned unchecked)
    file(READ "${WORK}/fetched/${name}.jar" content)
    if(NOT content STREQUAL "jar\n")
        message(FATAL_ERROR "Pinned download ${name} differs")
    endif()
endforeach()
message(STATUS "Developer tool installer passed")
