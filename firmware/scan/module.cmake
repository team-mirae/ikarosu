# EC scan and calibration (docs/spec/ec-scan.md, calibration.md), the settings record (eeprom.md).
# scan_ram.c holds the RAM-resident pass and decision code (.RamFunc): compiled without LTO.
list(APPEND MODULE_SRC
  scan/scan_hw.c
  scan/scan_logic.c
  scan/scan_task.c
  scan/settings_record.c
)
list(APPEND MODULE_NO_LTO_SRC scan/scan_ram.c)
list(APPEND MODULE_INC scan)
