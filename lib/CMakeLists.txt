#BSD 3-Clause License
#
#Copyright (c) 2026, Fraunhofer HHI
#
#Redistribution and use in source and binary forms, with or without
#modification, are permitted provided that the following conditions are met:
#
#1. Redistributions of source code must retain the above copyright notice, this
#   list of conditions and the following disclaimer.
#
#2. Redistributions in binary form must reproduce the above copyright notice,
#   this list of conditions and the following disclaimer in the documentation
#   and/or other materials provided with the distribution.
#
#3. Neither the name of the copyright holder nor the names of its
#   contributors may be used to endorse or promote products derived from
#   this software without specific prior written permission.
#
#THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
#AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
#IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
#DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
#FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
#DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
#SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
#CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
#OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
#OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

cmake_minimum_required(VERSION 3.17...3.28)

project(naahil LANGUAGES C CXX)

include(FetchContent)

set(NAAHIL_NAAICE_GIT_URL "https://github.com/naaice-greenhpc/naa-communication-library.git"
    CACHE STRING "Repository of the NAAICE communication library")
set(NAAHIL_NAAICE_GIT_TAG "2a1355c78e05caaaac14642f5bd63381161234ca"
    CACHE STRING "Commit of the NAAICE communication library")

# A consumer that already builds the communication library keeps its copy.
if(NOT TARGET naaice::low_level)
    FetchContent_Declare(naaice
        GIT_REPOSITORY ${NAAHIL_NAAICE_GIT_URL}
        GIT_TAG ${NAAHIL_NAAICE_GIT_TAG}
        GIT_SUBMODULES_RECURSE TRUE)
    FetchContent_GetProperties(naaice)
    if(NOT naaice_POPULATED)
        FetchContent_Populate(naaice)
        add_subdirectory(${naaice_SOURCE_DIR} ${naaice_BINARY_DIR} EXCLUDE_FROM_ALL)
    endif()
endif()

FetchContent_Declare(json_header
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp
    DOWNLOAD_NO_EXTRACT TRUE)
FetchContent_MakeAvailable(json_header)

add_library(naahil STATIC
    NaaHilLib/NaaContext.cpp
    NaaHilLib/SwNaa.cpp)
add_library(naahil::naahil ALIAS naahil)
target_compile_features(naahil PUBLIC cxx_std_17)

# Both include styles are in use, NaaHilLib/NaaPool.h from the codec and NaaPool.h within the library.
target_include_directories(naahil
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/NaaHilLib
        ${json_header_SOURCE_DIR})

# NAAICE_DISABLE_LOGGING has to reach every ulog caller. Linking microlog would instead make each
# consumer compile its own ulog.c, since microlog exports it as an interface source.
get_target_property(_ulog_definitions microlog INTERFACE_COMPILE_DEFINITIONS)
get_target_property(_ulog_include_dirs microlog INTERFACE_INCLUDE_DIRECTORIES)
if(_ulog_definitions)
    target_compile_definitions(naahil PUBLIC ${_ulog_definitions})
endif()
if(_ulog_include_dirs)
    target_include_directories(naahil PUBLIC ${_ulog_include_dirs})
endif()

target_link_libraries(naahil
    PUBLIC
        naaice::low_level
        naaice::swnaa)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    add_executable(naahil_loopback test/loopback.cpp)
    target_link_libraries(naahil_loopback naahil)
endif()
