# What CMake to start at
cmake_minimum_required(VERSION 3.13)

# export compile_commands.json file for clangd and IDEs
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# initialize the SDK based on PICO_SDK_PATH
# note: this must happen before project()
include(pico_sdk_import.cmake)

# Set the name and version of the project
project(PicoROMDump VERSION 1.0.0)

# Init SDK
pico_sdk_init()

add_executable(PicoROMDump
    main.c
)

# Link the Project to an extra library (pico_stdlib)
target_link_libraries(PicoROMDump pico_stdlib)

# Enable USB stdio, disable UART
# TODO: reverse these for USB usage
pico_enable_stdio_usb(PicoROMDump 0)
pico_enable_stdio_uart(PicoROMDump 1)

# create map/bin/hex/uf2 file in addition to ELF.
pico_add_extra_outputs(PicoROMDump)
