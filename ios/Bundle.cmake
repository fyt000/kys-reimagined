# Use the native game and its existing SDL callbacks for the device build.
enable_language(OBJCXX)
# Only one SDK is built here. Keep $(EFFECTIVE_PLATFORM_NAME) out of the
# bundle path consumed by the external packager.
set_property(GLOBAL PROPERTY XCODE_EMIT_EFFECTIVE_PLATFORM_NAME OFF)
set(ios_dir "${CMAKE_CURRENT_LIST_DIR}")
set(catalog "${CMAKE_CURRENT_BINARY_DIR}/Assets.xcassets")
configure_file("${ios_dir}/AppIcon.json" "${catalog}/AppIcon.appiconset/Contents.json" COPYONLY)
configure_file("${KYS_ROOT}/assets/app_icon.png" "${catalog}/AppIcon.appiconset/Icon.png" COPYONLY)
set_source_files_properties("${catalog}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
target_sources(kys PRIVATE "${ios_dir}/IOSPlatform.mm" "${catalog}")
target_include_directories(kys_game_lib PUBLIC "${ios_dir}")
target_link_options(kys PRIVATE "LINKER:-no_adhoc_codesign")
target_link_libraries(kys PRIVATE "-framework UIKit" "-framework QuartzCore")
set_target_properties(kys PROPERTIES
    OBJCXX_STANDARD 23
    OBJCXX_STANDARD_REQUIRED YES
    MACOSX_BUNDLE YES
    MACOSX_BUNDLE_INFO_PLIST "${ios_dir}/Info.plist.in"
    OUTPUT_NAME KYSChess
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "io.github.fyt000.kyschess"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
    XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED NO
)
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/app-$<CONFIG>.txt" CONTENT "$<TARGET_BUNDLE_DIR:kys>")
