# EC scan and calibration (archived-docs/20261202/spec/ec-scan.md, calibration.md), the settings record (eeprom.md).
# scan_ram.c holds the RAM-resident pass and decision code (.RamFunc): compiled without LTO.
list(APPEND MODULE_SRC
  scan/scan_hw.c
  scan/scan_logic.c
  scan/scan_task.c
  scan/scan_diag.c
  scan/settings_record.c
)
list(APPEND MODULE_NO_LTO_SRC scan/scan_ram.c)
list(APPEND MODULE_INC scan)

# Op-amp warm-up (ec-scan.md "Start of pass" 6; open question 8): the spec values are 100 µs on USB and 200 µs on
# battery (scan_internal.h). For the hardware sweep only, a build can set other values in µs (firmware/build.sh
# passes IKAROSU_SCAN_WARMUP_USB_US / IKAROSU_SCAN_WARMUP_BAT_US through). Empty = the spec value.
set(IKAROSU_SCAN_WARMUP_USB_US "" CACHE STRING "op-amp warm-up on USB in µs (empty: 100, the spec value)")
set(IKAROSU_SCAN_WARMUP_BAT_US "" CACHE STRING "op-amp warm-up on battery in µs (empty: 200, the spec value)")
foreach(_w USB BAT)
  set(_v "${IKAROSU_SCAN_WARMUP_${_w}_US}")
  if(NOT _v STREQUAL "")
    if(NOT _v MATCHES "^[0-9]+$" OR _v GREATER 10000)
      message(FATAL_ERROR "IKAROSU_SCAN_WARMUP_${_w}_US must be 0-10000 (µs)")
    endif()
    add_compile_definitions(SCAN_OPAMP_WARMUP_${_w}_US=${_v}u)
    message(WARNING "scan: op-amp warm-up on ${_w} = ${_v} µs (sweep build, not the spec value)")
  endif()
endforeach()
