# hybrid/: power source and clock switch, the radio link (SPI1 slave), Bluetooth profiles and output selection,
# battery, power button, sleep/OFF/STOP, LED overrides (docs/spec/hybrid.md); the settings-record writer (main,
# eeprom.md "Save"). Included by firmware/CMakeLists.txt.
set(_H ${CMAKE_CURRENT_LIST_DIR})
list(APPEND MODULE_SRC
  ${_H}/hybrid_link.c
  ${_H}/hybrid_logic.c
  ${_H}/hybrid_hw.c
  ${_H}/hybrid_task.c
)
if(IKAROSU_VARIANT STREQUAL "main")
  list(APPEND MODULE_SRC ${_H}/settings_writer.c)
endif()
list(APPEND MODULE_INC ${_H})
