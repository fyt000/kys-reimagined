cmake_minimum_required(VERSION 3.20)
project(kys_soundfont LANGUAGES CXX)

find_package(Python REQUIRED COMPONENTS Interpreter Development.Module)
find_package(pybind11 CONFIG REQUIRED)
find_package(Vorbis CONFIG REQUIRED)
find_package(Stb REQUIRED)

pybind11_add_module(_soundfont MODULE soundfont.cpp)
target_compile_features(_soundfont PRIVATE cxx_std_17)
target_include_directories(_soundfont PRIVATE ${Stb_INCLUDE_DIR})
target_link_libraries(_soundfont PRIVATE Vorbis::vorbisenc Vorbis::vorbis Ogg::ogg)
set_target_properties(_soundfont PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<CONFIG>")
