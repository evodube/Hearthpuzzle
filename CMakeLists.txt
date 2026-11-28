cmake_minimum_required(VERSION 3.24)
project(Hearthpuzzle VERSION 0.5.12 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---- CommonLibSSE-NG (git submodule, the same commit as SkyrimYacht and Hearthshop): one DLL for SE 1.5.97 and AE
set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(extern/CommonLibSSE-NG EXCLUDE_FROM_ALL)
include(extern/CommonLibSSE-NG/cmake/CommonLibSSE.cmake)

find_package(imgui CONFIG REQUIRED)
find_path(STB_INCLUDE_DIRS "stb_image.h" REQUIRED)

add_commonlibsse_plugin(${PROJECT_NAME}
    AUTHOR "evodube"
    USE_ADDRESS_LIBRARY
    SOURCES src/plugin/main.cpp src/plugin/Config.cpp
    src/plugin/Menu.cpp src/plugin/Music.cpp src/plugin/Table3D.cpp src/plugin/StbVorbis.cpp src/plugin/Art.cpp src/plugin/Dds.cpp src/plugin/Pictures.cpp
            src/plugin/Puzzles.cpp src/plugin/Place.cpp src/plugin/Table.cpp src/plugin/Overlay.cpp src/plugin/Lang.cpp
            src/sim/Jigsaw.cpp)

target_include_directories(${PROJECT_NAME} PRIVATE src/plugin extern/SKSEMenuFramework ${STB_INCLUDE_DIRS})
target_precompile_headers(${PROJECT_NAME} PRIVATE src/plugin/PCH.h)
target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(${PROJECT_NAME} PRIVATE imgui::imgui d3d11 dxgi dxguid ole32 shell32 uuid winmm d3dcompiler)

if (MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE /utf-8 /permissive- /Zc:preprocessor)
    target_link_options(${PROJECT_NAME} PRIVATE "$<$<CONFIG:Release>:/DEBUG:FULL;/OPT:REF;/OPT:ICF>")
    # the puzzle is plain C++ with no PCH of its own (it's tested without the game)
    set_source_files_properties(src/sim/Jigsaw.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
endif()
