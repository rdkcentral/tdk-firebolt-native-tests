##########################################################################
# If not stated otherwise in this file or this component's Licenses.txt
# file the following copyright and licenses apply:
#
# Copyright 2026 RDK Management
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
##########################################################################

cmake_minimum_required(VERSION 3.16)
project(device-uid-gtest LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Built by the firebolt-native-test Yocto recipe, which supplies dependencies
# and headers from do_resolve_platform_headers.
#
# Skeleton FireboltClient: only the public headers are used at build time and
# a one-symbol stub library with the device's SONAME satisfies the linker. The
# real libFireboltClient on the device provides the implementation at runtime.
set(FIREBOLT_CLIENT_INC "" CACHE PATH "firebolt-cpp-client include directory")
set(FIREBOLT_TRANSPORT_INC "" CACHE PATH "firebolt-cpp-transport include directory")
set(FIREBOLT_SONAME "libFireboltClient.so.0" CACHE STRING
    "SONAME of the device's libFireboltClient (readelf -d on the device)")
foreach(_inc FIREBOLT_CLIENT_INC FIREBOLT_TRANSPORT_INC)
    if(NOT EXISTS "${${_inc}}/firebolt")
        message(FATAL_ERROR "${_inc} must point at a directory containing firebolt/")
    endif()
endforeach()

set(FIREBOLT_LEGACY_RPC_V1 false)
set(_fb_gen "${CMAKE_CURRENT_BINARY_DIR}/firebolt-generated")
configure_file("${FIREBOLT_TRANSPORT_INC}/firebolt/config.h.in"
    "${_fb_gen}/firebolt/config.h" @ONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/skeleton/src/client_export.h"
    "${_fb_gen}/firebolt/client_export.h" COPYONLY)

add_library(firebolt_client_skeleton SHARED
    "${CMAKE_CURRENT_SOURCE_DIR}/skeleton/src/firebolt_client_skeleton.cpp")
target_include_directories(firebolt_client_skeleton PUBLIC
    "${_fb_gen}" "${FIREBOLT_CLIENT_INC}" "${FIREBOLT_TRANSPORT_INC}")
set_target_properties(firebolt_client_skeleton PROPERTIES
    OUTPUT_NAME "${FIREBOLT_SONAME}"
    PREFIX ""
    SUFFIX ""
    NO_SONAME TRUE
    LINK_FLAGS "-Wl,-soname,${FIREBOLT_SONAME}"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/skeleton")

find_package(GTest CONFIG REQUIRED)
find_package(Threads REQUIRED)

# Every Source/src/*.cpp compiles into the one binary (framework runtime, backend,
# main, and each module). Public headers live under Source/include/. The module is
# chosen at runtime via the interactive menu or --module=<Name>.
file(GLOB SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Source/src/*.cpp")

add_executable(firebolt-native ${SOURCES})

target_include_directories(firebolt-native PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source/include")

target_link_libraries(firebolt-native
    PRIVATE
        firebolt_client_skeleton
        GTest::gtest
        Threads::Threads)

# Harden the binary (matches the reference app's secure linker flags).
target_link_options(firebolt-native PRIVATE
    -Wl,-z,relro -Wl,-z,now)

install(TARGETS firebolt-native RUNTIME DESTINATION bin)
