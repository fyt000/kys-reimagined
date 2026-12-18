# The standalone dependency build has no vcpkg toolchain.
cmake_minimum_required(VERSION 3.18)
find_package(Git REQUIRED)
set(port "${CMAKE_CURRENT_LIST_DIR}/../ports/tinysoundfont")
include("${port}/source.cmake")
set(archive "${WORK_DIR}/TinySoundFont-${TSF_REV}.tar.gz")
set(source "${WORK_DIR}/TinySoundFont-${TSF_REV}")
file(DOWNLOAD "https://codeload.github.com/schellingb/TinySoundFont/tar.gz/${TSF_REV}"
    "${archive}" EXPECTED_HASH "SHA512=${TSF_SHA512}" TLS_VERIFY ON)
file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${WORK_DIR}" PATTERNS "TinySoundFont-${TSF_REV}/tsf.h")
execute_process(
    COMMAND "${GIT_EXECUTABLE}" -c core.autocrlf=false --work-tree=. --git-dir=.git
        apply --whitespace=nowarn "${port}/kys-synthesis.patch"
    WORKING_DIRECTORY "${source}" RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Failed to apply the KYS synthesis patch")
endif()
file(INSTALL "${source}/tsf.h" DESTINATION "${DESTINATION}/tinysoundfont")
