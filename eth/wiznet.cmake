# WIZnet Ethernet (W5500, W6100, W6300) for Pinscope on the Pico SDK. After pinscope.cmake:
#
#   include(<pinscope>/eth/wiznet.cmake)
#   pinscope_wiznet(w5500)                       # or w6100, w6300
#   target_link_libraries(app pinscope pinscope_wiznet pico_async_context_freertos
#     pico_lwip_freertos FreeRTOS-Kernel-Heap4 ...)
#
# WIZnet's own code does the talking to the chip, unchanged, at a fixed version:
#   ioLibrary_Driver (MIT)      registers and buffers of every chip
#   WIZnet-PICO-C (BSD-3/MIT)   QSPI on the RP2350's PIO, for the W6300 only
# Both are downloaded into the build directory, unless WIZNET_IOLIBRARY_PATH
# and WIZNET_PICO_C_PATH (variable or environment) name copies you have.
set(PINSCOPE_ETH_DIR ${CMAKE_CURRENT_LIST_DIR})
include(FetchContent)

function(pinscope_wiznet_source name var url) # sets ${var} to the source directory
  if(NOT ${var} AND DEFINED ENV{${var}})
    set(${var} $ENV{${var}})
  endif()
  if(NOT ${var})
    if(POLICY CMP0169)
      cmake_policy(SET CMP0169 OLD) # populate only: we pick the files ourselves
    endif()
    if(POLICY CMP0135)
      cmake_policy(SET CMP0135 NEW)
    endif()
    FetchContent_Declare(${name} URL ${url})
    FetchContent_GetProperties(${name})
    if(NOT ${name}_POPULATED)
      FetchContent_Populate(${name})
    endif()
    set(${var} ${${name}_SOURCE_DIR})
  endif()
  set(${var} ${${var}} PARENT_SCOPE)
endfunction()

function(pinscope_wiznet chip)
  if(NOT chip MATCHES "^w(5500|6100|6300)$")
    message(FATAL_ERROR "pinscope_wiznet: w5500, w6100 or w6300, not '${chip}'")
  endif()
  set(number ${CMAKE_MATCH_1})
  pinscope_wiznet_source(wiznet_iolibrary WIZNET_IOLIBRARY_PATH
    https://github.com/Wiznet/ioLibrary_Driver/archive/86f8d55b885b82482833134e3a667b17d99b17e2.tar.gz) # v3.3.0
  set(io ${WIZNET_IOLIBRARY_PATH}/Ethernet)

  add_library(pinscope_wiznet INTERFACE)
  target_sources(pinscope_wiznet INTERFACE
    ${PINSCOPE_ETH_DIR}/ps_wiznet.c ${io}/wizchip_conf.c ${io}/W${number}/w${number}.c)
  target_include_directories(pinscope_wiznet INTERFACE ${PINSCOPE_ETH_DIR} ${io})
  target_compile_definitions(pinscope_wiznet INTERFACE _WIZCHIP_=${number} PS_WIZNET_CHIP=${number})
  target_link_libraries(pinscope_wiznet INTERFACE hardware_spi pico_unique_id)

  if(number EQUAL 6300)
    pinscope_wiznet_source(wiznet_pico_c WIZNET_PICO_C_PATH
      https://github.com/WIZnet-ioNIC/WIZnet-PICO-C/archive/2f494fc57a0e950aa80749470ffe201206043cfe.tar.gz)
    set(port ${WIZNET_PICO_C_PATH}/port)
    pico_generate_pio_header(pinscope_wiznet ${port}/ioLibrary_Driver/src/wizchip_qspi_pio.pio)
    target_sources(pinscope_wiznet INTERFACE ${port}/ioLibrary_Driver/src/wizchip_qspi_pio.c)
    target_include_directories(pinscope_wiznet INTERFACE ${port} ${port}/ioLibrary_Driver/inc)
    target_compile_definitions(pinscope_wiznet INTERFACE
      _WIZCHIP_QSPI_MODE_=QSPI_QUAD_MODE DEVICE_BOARD_NAME=W6300_EVB_PICO2)
    target_link_libraries(pinscope_wiznet INTERFACE hardware_pio hardware_dma hardware_clocks)
  endif()
  # No WiFi chip under Pinscope.
  target_compile_definitions(pinscope INTERFACE PS_PICO_CYW43=0)
endfunction()
