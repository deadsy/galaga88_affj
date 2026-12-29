# Galaga '88 for the Adafruit Fruit Jam: firmware build (see the top-level Makefile).
cmake_minimum_required(VERSION 3.13)

include(pico_sdk_import.cmake)

project(galaga88 C CXX ASM)
set(CMAKE_C_STANDARD 11)

pico_sdk_init()

set(ROMSET galaga88 CACHE STRING "ROM set (tools/mkroms.py)")
set(ROM_DIR ${CMAKE_CURRENT_LIST_DIR}/../roms)
set(ROM_BLOB ${CMAKE_BINARY_DIR}/${ROMSET}.rom)
add_custom_command(
  OUTPUT ${ROM_BLOB}
  COMMAND python3 -I ${CMAKE_CURRENT_LIST_DIR}/../tools/mkroms.py ${ROM_DIR} ${ROMSET} ${ROM_BLOB}
  DEPENDS ${CMAKE_CURRENT_LIST_DIR}/../tools/mkroms.py
          ${ROM_DIR}/galaga88.zip ${ROM_DIR}/galag88b.zip ${ROM_DIR}/galag88j.zip
  COMMENT "Packing ROM set ${ROMSET}")
add_custom_target(rom_blob DEPENDS ${ROM_BLOB})
configure_file(fw/romdata.S.in ${CMAKE_BINARY_DIR}/romdata.S @ONLY)
set_source_files_properties(${CMAKE_BINARY_DIR}/romdata.S PROPERTIES OBJECT_DEPENDS ${ROM_BLOB})

execute_process(
  COMMAND git describe --always --dirty --tags
  WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
  OUTPUT_VARIABLE G88_VERSION
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET)
if(NOT G88_VERSION)
  set(G88_VERSION unknown)
endif()

add_executable(galaga88
  fw/main.c
  fw/dvi.c
  fw/audio.c
  fw/input.c
  core/ns1.c
  core/ns1_video.c
  core/m6809.c
  core/hd63701.c
  core/ym2151.c
  core/cus30.c
  ${CMAKE_BINARY_DIR}/romdata.S
)
add_dependencies(galaga88 rom_blob)

target_include_directories(galaga88 PRIVATE ${CMAKE_CURRENT_LIST_DIR}/fw ${CMAKE_CURRENT_LIST_DIR}/core)
target_compile_options(galaga88 PRIVATE
  -Wall -Wextra
  $<$<COMPILE_LANGUAGE:C>:-Wstrict-prototypes>
  -Werror
  -O2
)
target_compile_definitions(galaga88 PRIVATE
  G88_VERSION="${G88_VERSION}"
  PICO_BUILD=1
  CFG_TUH_RPI_PIO_USB=1
)

pico_generate_pio_header(galaga88 ${CMAKE_CURRENT_LIST_DIR}/fw/i2s.pio)

target_link_libraries(galaga88 PRIVATE
  pico_stdlib
  pico_multicore
  hardware_dma
  hardware_irq
  hardware_pio
  hardware_i2c
  hardware_clocks
  hardware_vreg
  hardware_pll
  tinyusb_host
  tinyusb_pico_pio_usb
)

pico_enable_stdio_uart(galaga88 0)
pico_enable_stdio_usb(galaga88 0)
pico_add_extra_outputs(galaga88)
