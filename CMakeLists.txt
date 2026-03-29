cmake_minimum_required(VERSION 3.16)

# Set the project name and C++ standard
project(PSVR2Updater C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Set output directory for executables
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/bin)

# Find libusb package using PkgConfig (vcpkg recommended for libusb)
find_package(PkgConfig REQUIRED)
pkg_check_modules(libusb REQUIRED IMPORTED_TARGET libusb-1.0)

add_executable(PSVR2Updater PSVR2Updater.cpp)

# Link the recenter executable against libusb
target_link_libraries(PSVR2Updater
    PRIVATE
    PkgConfig::libusb
)