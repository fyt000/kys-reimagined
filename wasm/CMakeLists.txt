cmake_minimum_required(VERSION 3.16)
project(kys-wasm)

option(KYS_SWARM_APP "Build the private SWARM web playtest" OFF)

get_filename_component(KYS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." REALPATH)
include("${KYS_ROOT}/cmake/KysSources.cmake")
include("${KYS_ROOT}/cmake/KysDeterministicFloatingPoint.cmake")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(WASM_DEPS_DIR)
    list(PREPEND CMAKE_PREFIX_PATH "${WASM_DEPS_DIR}")
    list(PREPEND CMAKE_FIND_ROOT_PATH "${WASM_DEPS_DIR}")
    set(SDL3_DIR "${WASM_DEPS_DIR}/share/sdl3")
    set(unordered_dense_DIR "${WASM_DEPS_DIR}/share/unordered_dense")
endif()

find_package(Boost CONFIG REQUIRED COMPONENTS algorithm container endian scope circular_buffer cobalt)
find_package(unordered_dense CONFIG REQUIRED)

kys_collect_all_game_sources(SRC_LIST "${KYS_ROOT}")
set(MUSIC_SOURCES "${KYS_ROOT}/src/MidiSequence.cpp" "${KYS_ROOT}/src/MusicSynth.cpp")
list(REMOVE_ITEM SRC_LIST ${MUSIC_SOURCES})

# Include directories
include_directories(
    ../src
    ../include
    ${WASM_DEPS_DIR}/include
)

# Link directories for pre-built WASM deps (vcpkg or manual)
link_directories(${WASM_DEPS_DIR}/lib)

# Compile flags (SDL3 and zlib come from vcpkg, not Emscripten ports)
if(CMAKE_BUILD_TYPE STREQUAL "Development")
    # Smaller objects reduce the work for Asyncify. Keep link optimization light.
    set(KYS_OPTIMIZATION -Os)
    set(KYS_LINK_OPTIMIZATION -O1)
else()
    set(KYS_OPTIMIZATION -O3)
    set(KYS_LINK_OPTIMIZATION -O3)
endif()
add_compile_options(
    ${KYS_OPTIMIZATION}
    -DNDEBUG
    # Coroutine cancellation must unwind presentation and workflow scopes.
    -fexceptions
)

# A dedicated, self-contained Worker keeps Vorbis decoding and synthesis off
# the Asyncify game stack. No pthread pool or cross-origin isolation required.
add_executable(music-worker music-worker.cpp ${MUSIC_SOURCES})
target_link_libraries(music-worker PRIVATE Boost::endian)
target_link_options(music-worker PRIVATE
    --no-entry ${KYS_LINK_OPTIMIZATION} -fexceptions -sENVIRONMENT=worker -sSINGLE_FILE=1
    -sEXPORTED_FUNCTIONS=_malloc,_free
    -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576 -sFILESYSTEM=0
    --pre-js "${CMAKE_CURRENT_SOURCE_DIR}/music-worker.js")
set_target_properties(music-worker PROPERTIES LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/music-worker.js")

# A dedicated, self-contained Worker keeps sprite decoding off the Asyncify game
# stack without pthreads or cross-origin isolation.
add_executable(sprite-worker sprite-worker.cpp "${KYS_ROOT}/src/TextureUpload.cpp")
target_link_libraries(sprite-worker
    SDL3_image
    webpdemux
    webpmux
    webp
    sharpyuv
    png
    SDL3
    z
)
target_link_options(sprite-worker PRIVATE
    --no-entry ${KYS_LINK_OPTIMIZATION} -fexceptions -sENVIRONMENT=worker -sSINGLE_FILE=1
    -sEXPORTED_FUNCTIONS=_malloc,_free
    -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576 -sFILESYSTEM=0
    --pre-js "${CMAKE_CURRENT_SOURCE_DIR}/sprite-worker.js")
set_target_properties(sprite-worker PROPERTIES LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/sprite-worker.js")

add_executable(kyschess ${SRC_LIST})
if(KYS_SWARM_APP)
    file(GLOB KYS_SWARM_SOURCES CONFIGURE_DEPENDS "${KYS_ROOT}/swarm/Swarm*.cpp")
    target_sources(kyschess PRIVATE ${KYS_SWARM_SOURCES})
    # Only the entry point changes. Keep ordinary game objects reusable by ccache.
    set_source_files_properties("${KYS_ROOT}/src/kys.cpp" PROPERTIES
        COMPILE_DEFINITIONS KYS_SWARM_APP INCLUDE_DIRECTORIES "${KYS_ROOT}/swarm")
    set_target_properties(kyschess PROPERTIES OUTPUT_NAME swarm)
    set(KYS_WEB_SHELL "${CMAKE_BINARY_DIR}/swarm-shell.html")
else()
    set(KYS_WEB_SHELL "${CMAKE_SOURCE_DIR}/shell.html")
endif()
add_dependencies(kyschess music-worker sprite-worker)
target_compile_definitions(kyschess PRIVATE BOOST_ASIO_DISABLE_THREADS)
kys_enable_deterministic_floating_point(kyschess)

# Link libraries: all from vcpkg wasm32-emscripten
target_link_libraries(kyschess
    Boost::algorithm
    Boost::container
    Boost::endian
    Boost::scope
    Boost::circular_buffer
    Boost::cobalt
    unordered_dense::unordered_dense
    SDL3_mixer
    SDL3_image
    webpdemux
    webpmux
    webp
    sharpyuv
    SDL3_ttf
    freetype
    plutosvg
    plutovg
    png
    brotlidec
    brotlicommon
    yaml-cpp
    zip
    bz2
    SDL3
    z
)
# Emscripten-specific link flags
set(EM_LINK_FLAGS
    "${KYS_LINK_OPTIMIZATION}"
    "-sASYNCIFY"
    "-sASYNCIFY_STACK_SIZE=262144"
    # Battle evaluation and image decoding need more than the default 64 KiB C++ stack.
    "-sSTACK_SIZE=1048576"
    "-sSTACK_OVERFLOW_CHECK=2"
    "-sALLOW_MEMORY_GROWTH=1"
    "-sINITIAL_MEMORY=268435456"
    "-sFORCE_FILESYSTEM=1"
    "-lidbfs.js"
    "-sASYNCIFY_IMPORTS=__syscall_openat"
    "-sASSERTIONS=1"
    "-fexceptions"
    "-sEXCEPTION_STACK_TRACES=1"
    "--profiling-funcs"
    "--shell-file \"${KYS_WEB_SHELL}\""
    "-sEXPORTED_RUNTIME_METHODS=['ccall']"
)

# Join list into a space-separated string for link flags
list(JOIN EM_LINK_FLAGS " " EM_LINK_FLAGS_STR)
set_target_properties(kyschess PROPERTIES LINK_FLAGS "${EM_LINK_FLAGS_STR}")
set_target_properties(kyschess PROPERTIES LINK_DEPENDS "${KYS_WEB_SHELL}")

# Output .html so emscripten generates the .js and .wasm alongside it
set_target_properties(kyschess PROPERTIES SUFFIX ".html")

configure_file(music-loader.js music-loader.js COPYONLY)
configure_file(sprite-loader.js sprite-loader.js COPYONLY)
configure_file(wasm-loader.js wasm-loader.js COPYONLY)
foreach(asset IN ITEMS offline.js saves.js site.webmanifest apple-touch-icon.png favicon.png icon-192.png icon-512.png)
    configure_file(${asset} ${asset} COPYONLY)
endforeach()
