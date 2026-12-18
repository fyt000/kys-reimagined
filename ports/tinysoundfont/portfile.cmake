include("${CMAKE_CURRENT_LIST_DIR}/source.cmake")
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO schellingb/TinySoundFont
    REF "${TSF_REV}"
    SHA512 "${TSF_SHA512}"
    PATCHES kys-synthesis.patch
)
file(INSTALL "${SOURCE_PATH}/tsf.h" DESTINATION "${CURRENT_PACKAGES_DIR}/include/tinysoundfont")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
