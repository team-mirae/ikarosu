# vial/: VIA/Vial commands, keycode translation, the unlock gate, the Vial definition (vial.md). Main build only.
set(_V ${CMAKE_CURRENT_LIST_DIR})
if(IKAROSU_VARIANT STREQUAL "main")
  list(APPEND MODULE_SRC ${_V}/vial.c ${_V}/vial_gate.c ${_V}/vial_translate.c)
endif()
list(APPEND MODULE_INC ${_V})
