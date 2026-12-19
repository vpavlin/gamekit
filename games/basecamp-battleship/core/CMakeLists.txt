cmake_minimum_required(VERSION 3.14)
project(BasecampBattleshipCoreModule LANGUAGES CXX)

if(DEFINED ENV{LOGOS_MODULE_BUILDER_ROOT})
    include($ENV{LOGOS_MODULE_BUILDER_ROOT}/cmake/LogosModule.cmake)
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/LogosModule.cmake")
    include(cmake/LogosModule.cmake)
else()
    message(FATAL_ERROR "LogosModule.cmake not found. Set LOGOS_MODULE_BUILDER_ROOT or ensure logos-module-builder is in your flake inputs.")
endif()

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/metadata.json" METADATA_JSON)
string(JSON MODULE_NAME GET ${METADATA_JSON} name)

# gk/ and mp/ are the gamekit SDK, vendored by sdk/vendor.sh (keep them in sync; don't edit them here).
# Basecamp Battleship is not a gamekit claim game: it uses gk::mp (the multiplayer layer) and the Delivery node.
logos_module(
    NAME ${MODULE_NAME}
    SOURCES
        src/basecamp_battleship_core_impl.h
        src/basecamp_battleship_core_impl.cpp
        src/bb.h
        src/bb.cpp
        src/bb_game.h
        src/bb_game.cpp
        src/bb_host.h
        src/bb_host.cpp
        mp/mp.h
        mp/mp.cpp
        mp/mp_delivery.h
        mp/mp_delivery.cpp
        gk/game.h
        gk/record.h
        gk/record.cpp
        gk/pow.h
        gk/pow.cpp
        gk/check.h
        gk/check.cpp
        gk/beacon.h
        gk/beacon.cpp
        gk/claim.h
        gk/claim.cpp
        gk/score.h
        gk/score.cpp
        gk/board.h
        gk/board.cpp
        gk/delivery_scores.h
        gk/delivery_scores.cpp
        gk/delivery_health.h
        gk/delivery_node.h
        gk/delivery_node.cpp
        gk/delivery_transport.hpp
        gk/segment_compat.hpp
        gk/claimer.h
        gk/rln_claim.h
        gk/rln_claim.cpp
    INCLUDE_DIRS src gk mp
)

find_path(SODIUM_INCLUDE_DIR sodium.h REQUIRED)
find_library(SODIUM_LIBRARY NAMES sodium libsodium REQUIRED)
target_include_directories(${MODULE_NAME}_module_plugin PRIVATE ${SODIUM_INCLUDE_DIR})
target_link_libraries(${MODULE_NAME}_module_plugin PRIVATE ${SODIUM_LIBRARY})

find_package(CURL REQUIRED)
target_link_libraries(${MODULE_NAME}_module_plugin PRIVATE CURL::libcurl)

find_package(Threads REQUIRED)
target_link_libraries(${MODULE_NAME}_module_plugin PRIVATE Threads::Threads)
