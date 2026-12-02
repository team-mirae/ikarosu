# hybrid/: power source and clock switch, the radio link (SPI1 slave), Bluetooth profiles and output selection,
# battery, power button, sleep/OFF/STOP, LED overrides (archived-docs/20261202/spec/hybrid.md); the settings-record writer (main,
# eeprom.md "Save"); the radio record (usb.md 7.5 sub 0x05). Included by firmware/CMakeLists.txt.
set(_H ${CMAKE_CURRENT_LIST_DIR})
list(APPEND MODULE_SRC
  ${_H}/hybrid_link.c
  ${_H}/hybrid_logic.c
  ${_H}/hybrid_hw.c
  ${_H}/hybrid_task.c
  ${_H}/radio_record.c
)
if(IKAROSU_VARIANT STREQUAL "main")
  list(APPEND MODULE_SRC ${_H}/settings_writer.c)
endif()
list(APPEND MODULE_INC ${_H})

# Attention pulse length (hybrid.md 5.6, revised 2026-12-01): a build setting, default 1600 µs (hybrid_logic.h).
# firmware/build.sh passes IKAROSU_RADIO_PULSE_US through. Empty = the default.
set(IKAROSU_RADIO_PULSE_US "" CACHE STRING "attention pulse in µs (empty: 1600, the spec default)")
if(NOT IKAROSU_RADIO_PULSE_US STREQUAL "")
  if(NOT IKAROSU_RADIO_PULSE_US MATCHES "^[0-9]+$" OR IKAROSU_RADIO_PULSE_US LESS 50 OR IKAROSU_RADIO_PULSE_US GREATER 10000)
    message(FATAL_ERROR "IKAROSU_RADIO_PULSE_US must be 50-10000 (µs)")
  endif()
  add_compile_definitions(HYB_ATTN_PULSE_US=${IKAROSU_RADIO_PULSE_US}u)
  message(WARNING "hybrid: attention pulse = ${IKAROSU_RADIO_PULSE_US} µs (build setting, not the 1600 µs default)")
endif()
