# keys/: key processing, layers, ANSI mode, presence chord, LEDs, keymap and its EEPROM slots (keys.md,
# indicators.md, eeprom.md "Keymap slots"). Included by firmware/CMakeLists.txt.
set(_K ${CMAKE_CURRENT_LIST_DIR})
list(APPEND MODULE_SRC
  ${_K}/keys.c
  ${_K}/keymap.c
  ${_K}/key_task.c
  ${_K}/indicators.c
  ${_K}/presence.c
  ${_K}/output_weak.c
  ${_K}/settings_weak.c
)
if(IKAROSU_VARIANT STREQUAL "main")
  list(APPEND MODULE_SRC ${_K}/ansi.c ${_K}/keymap_store.c)
endif()
list(APPEND MODULE_INC ${_K})
