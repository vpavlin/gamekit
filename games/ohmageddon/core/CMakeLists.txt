cmake_minimum_required(VERSION 3.14)
project(OhmageddonCoreModule LANGUAGES CXX)

if(DEFINED ENV{LOGOS_MODULE_BUILDER_ROOT})
    include($ENV{LOGOS_MODULE_BUILDER_ROOT}/cmake/LogosModule.cmake)
else()
    message(FATAL_ERROR "LogosModule.cmake not found. Set LOGOS_MODULE_BUILDER_ROOT.")
endif()

# rt/ is gamekit's real-time SDK, vendored by sdk/vendor.sh (keep it in sync; don't edit it here).
file(GLOB RT_SOURCES CONFIGURE_DEPENDS rt/*.cpp rt/*.h)
logos_module(
    NAME ohmageddon_core
    SOURCES
        src/ohmageddon_core_impl.h src/ohmageddon_core_impl.cpp
        src/arena.h src/arena.cpp src/arena_map.h src/play.h src/play.cpp src/game.h src/game.cpp src/pointer.h src/pointer.cpp
        ${RT_SOURCES}
    INCLUDE_DIRS src rt lib
    EXTERNAL_LIBS libp2p
)
find_path(SODIUM_INCLUDE_DIR sodium.h REQUIRED)
find_library(SODIUM_LIBRARY NAMES sodium libsodium REQUIRED)
target_include_directories(ohmageddon_core_module_plugin PRIVATE ${SODIUM_INCLUDE_DIR})
target_link_libraries(ohmageddon_core_module_plugin PRIVATE ${SODIUM_LIBRARY} tinycbor ${CMAKE_DL_LIBS})
