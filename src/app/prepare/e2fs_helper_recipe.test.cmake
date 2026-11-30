# Builds the e2fsprogs image helpers of this host with their recipe, src/app/prepare/e2fsprogs_build.cmake, and checks
# every helper pinned for the host in e2fsprogs.helpers of src/app/toolchain.json against its pin. It needs the pinned
# Zig, a POSIX shell, make and the network for the e2fsprogs tarball.
# Usage: cmake -DWORK=<fresh directory> -P e2fs_helper_recipe.test.cmake
cmake_minimum_required(VERSION 3.29)
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
if(NOT WORK)
    message(FATAL_ERROR "WORK is required")
endif()
if(CMAKE_HOST_APPLE)
    set(host darwin-arm64)
else()
    set(host linux-x64)
endif()
file(REMOVE_RECURSE "${WORK}")
execute_process(COMMAND "${CMAKE_COMMAND}" -DVOYEMU_E2FS_TARGET=${host} "-DVOYEMU_E2FS_OUTPUT=${WORK}"
                        -P "${root}/src/app/prepare/e2fsprogs_build.cmake"
                RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "e2fsprogs helper recipe failed: ${result}")
endif()
file(READ "${root}/src/app/toolchain.json" pins)
string(JSON count LENGTH "${pins}" e2fsprogs helpers ${host})
math(EXPR last "${count} - 1")
foreach(index RANGE ${last})
    string(JSON helper MEMBER "${pins}" e2fsprogs helpers ${host} ${index})
    string(JSON pinned GET "${pins}" e2fsprogs helpers ${host} ${helper} sha256)
    file(SHA256 "${WORK}/${helper}-${host}" built)
    if(NOT built STREQUAL pinned)
        message(FATAL_ERROR "The recipe builds ${helper} ${built}, the pin is ${pinned}")
    endif()
    message(STATUS "${helper} reproduces its pin")
endforeach()
file(REMOVE_RECURSE "${WORK}")
