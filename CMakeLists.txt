cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(PROGRAM_NAME calypso-firmware)

#So far needed, something odd happens with optimization
set(CMAKE_BUILD_TYPE RELEASE)

#set(LOG 3)

set(FVERSION "0.35")

# XIP flash at sys_clk / 4 (62.5 MHz at 250 MHz). At / 2 (125 MHz) PSRAM traffic
# on the powerpack makes instruction fetches fail (HardFault, OSD dead) after a
# while. Must come before the SDK import so boot stage 2 is built with it.
add_compile_definitions(PICO_FLASH_SPI_CLKDIV=4)

# The code has to know the flash size too, the firmware update writes above 8 MB. The
# variable below only reaches the compiler when the project is configured twice, so
# without this the firmware of a clean build directory cannot update itself.
add_compile_definitions(PICO_FLASH_SIZE_BYTES=16777216)

# No core can read or write the SD card directly, only the disk images
add_compile_definitions(SD_NO_RAW_ACCESS)

# f_unlink, f_rename, f_stat and f_chmod, for the uploads through the serial port
add_compile_definitions(FATFS_FULL_API)

# Print the CPU time of the MIDI synth every 5 seconds: cmake -DMIDI_STATS=ON
option(MIDI_STATS "Print the MIDI synth timing" OFF)
if (MIDI_STATS)
    add_compile_definitions(MIDI_STATS)
endif()

include(pico_sdk_import.cmake)
include(pico_extras_import.cmake)

project(${PROGRAM_NAME})

# The Calypso board carries a VCC-GND RP2040 module with a 16 MB (W25Q128) part.
# The SDK sizes the linker flash region from this variable (default 2 MB for the
# PICO board), and the wavetable palette plus the sample voices push the image
# past 2 MB, so without it nothing can be placed above the first 2 MB.
set(PICO_FLASH_SIZE_BYTES 16777216 CACHE STRING "RP2040 XIP flash size (16 MB part)")

# initialize the sdk
pico_sdk_init()


add_subdirectory(src)

add_custom_target(upload openocd -f interface/cmsis-dap.cfg  -f target/rp2040.cfg -c \"adapter speed 5000\; program src/calypso-firmware.elf verify\;reset\;shutdown\")
