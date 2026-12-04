####
# USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
# for interfacing one or two MOS SID chips and/or hardware SID emulators over
# (WEB)USB with your computer, phone or ASID supporting player
#
# CMakeLists.txt
# This file is part of USBSID-Pico (https://github.com/LouDnl/USBSID-Pico)
# File author: LouD
#
# Copyright (c) 2026 LouD
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, version 2.
#
# This program is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
# General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program. If not, see <http://www.gnu.org/licenses/>.
####

### Usage
# cmake -S . -B build && cmake --build build -j$(nproc)

### Cmake minimum version
cmake_minimum_required(VERSION 3.17)

### CMake stuff for ZED
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

### Project magic sprinkles
set(PROJECT_NAME cfg_usbsid)
set(EXECUTABLE ${PROJECT_NAME} CACHE STRING "EXECUTABLE")

### Project type
project(${PROJECT_NAME} C CXX ASM)

### C++ standard for the driver
set(CMAKE_CXX_STANDARD 17)

### Include
include_directories(".")

### Create and enable PkgConfig
find_package(PkgConfig REQUIRED)

### Prefer static libraries on Windows, fall back to import libraries
if (WIN32)
set(CMAKE_FIND_LIBRARY_SUFFIXES .a ${CMAKE_FIND_LIBRARY_SUFFIXES})
endif (WIN32)

### Create `PkgConfig::<MODULE>` variables
pkg_check_modules(libusb REQUIRED IMPORTED_TARGET libusb-1.0)

### Threads, the driver uses pthreads
find_package(Threads REQUIRED)

### Libraries to link
if (UNIX)
set(TARGET_LL
  PkgConfig::libusb
  Threads::Threads
)
endif (UNIX)
if (WIN32)
set(TARGET_LL
  PkgConfig::libusb
  Threads::Threads
  -lwinmm
  -static
)
endif (WIN32)

### USBSID-Pico-driver sources, sets US_DRIVER_DIR and US_DRIVER_SOURCES
include(${CMAKE_CURRENT_LIST_DIR}/../usbsid-driver.cmake)

### Source is horse ofcourse ofcourse
set(SOURCEFILES
  cfg_usbsid.c
  cfg_clone.c
  cfg_clone_bus.c
  cfg_clone_bus_usb.c
  cfg_clone_chips.c
  inih/ini.c
  ${US_DRIVER_SOURCES}
)

### Header directories to include
set(TARGET_INCLUDE_DIRS PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${CMAKE_CURRENT_LIST_DIR}/inih
  ${US_DRIVER_DIR}
  /usr/local/lib
  /usr/local/include
  /usr/lib
  /usr/include
)

### Compile time
add_executable(${EXECUTABLE} ${SOURCEFILES})
### Copy build output to main directory
add_custom_command(TARGET
  ${EXECUTABLE}
  POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:${EXECUTABLE}> ${CMAKE_CURRENT_LIST_DIR})
### Remove build output from build directory
add_custom_command(TARGET
  ${EXECUTABLE}
  POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E rm $<TARGET_FILE:${EXECUTABLE}>)

target_include_directories(${EXECUTABLE} ${TARGET_INCLUDE_DIRS})
target_link_libraries(${EXECUTABLE} ${TARGET_LL})
target_sources(${EXECUTABLE} PUBLIC ${SOURCEFILES})

### Clone bus layer tests, mock bus only, no driver and no board
### cmake -S . -B build -DCFG_CLONE_TESTS=ON && cmake --build build && (cd build && ctest)
option(CFG_CLONE_TESTS "Build and register the cfg_clone_test ctest target" OFF)
if(CFG_CLONE_TESTS)
  enable_testing()
  add_executable(cfg_clone_test
    tests/cfg_clone_test.c
    cfg_clone_bus.c
    cfg_clone_chips.c
  )
  target_include_directories(cfg_clone_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
    ${US_DRIVER_DIR}
  )
  target_compile_options(cfg_clone_test PRIVATE -Wall -Wextra)
  add_test(NAME cfg_clone_test COMMAND cfg_clone_test)
endif(CFG_CLONE_TESTS)
