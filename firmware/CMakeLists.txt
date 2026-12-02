# ikarosu clean-room firmware for the HHKB Professional HYBRID Type-S (JIS), STM32L072 Bank 2.
# Build with firmware/build.sh (Docker toolchain image ikarosu-toolchain).
cmake_minimum_required(VERSION 3.20)
project(ikarosu_fw C ASM)

set(IKAROSU_VERSION "" CACHE STRING "Version: firmware/VERSION, then -<commit> (build.sh); the PFU splash shows the part before the first -")
set(IKAROSU_VARIANT "main" CACHE STRING "main or recovery")
if(IKAROSU_VERSION STREQUAL "")
  file(STRINGS ${CMAKE_SOURCE_DIR}/VERSION _v LIMIT_COUNT 1)
  set(IKAROSU_VERSION "${_v}-dev")
endif()
if(NOT IKAROSU_VERSION MATCHES "^[A-Za-z0-9._-]+$")
  message(FATAL_ERROR "IKAROSU_VERSION may hold only letters, digits, '.', '_' and '-': ${IKAROSU_VERSION}")
endif()
if(IKAROSU_VARIANT STREQUAL "main")
  set(VARIANT_DEFINE IKAROSU_VARIANT_MAIN=1)
elseif(IKAROSU_VARIANT STREQUAL "recovery")
  set(VARIANT_DEFINE IKAROSU_VARIANT_RECOVERY=1)
else()
  message(FATAL_ERROR "IKAROSU_VARIANT must be main or recovery")
endif()

set(GEN_DIR ${CMAKE_BINARY_DIR}/generated)
file(WRITE ${GEN_DIR}/ikarosu_version.h.tmp "#define IKAROSU_VERSION \"${IKAROSU_VERSION}\"\n")
configure_file(${GEN_DIR}/ikarosu_version.h.tmp ${GEN_DIR}/ikarosu_version.h COPYONLY)

set(FREERTOS ${CMAKE_SOURCE_DIR}/third_party/FreeRTOS-Kernel)
set(FREERTOS_PORT ${FREERTOS}/portable/GCC/ARM_CM0)
set(LDSCRIPT ${CMAKE_SOURCE_DIR}/platform/stm32l072_bank2.ld)

set(PLATFORM_SRC
  platform/clock.c
  platform/identity.c
  platform/nvm.c
  platform/platform.c
  platform/sw6.c
  platform/timing.c
)
# Outside LTO: RAM code (.RamFunc), the vector table/reset code, and the C library replacements.
set(NO_LTO_SRC
  platform/ramfunc.c
  platform/startup.c
  platform/libc_min.c
)
set(CORE_SRC
  core/main.c
  core/rtos_hooks.c
  core/tasks.c
)
set(RTOS_SRC
  ${FREERTOS}/list.c
  ${FREERTOS}/queue.c
  ${FREERTOS}/tasks.c
  ${FREERTOS_PORT}/port.c
  ${FREERTOS_PORT}/portasm.c
)

# Modules: each directory below has its own module.cmake that appends to MODULE_SRC, MODULE_NO_LTO_SRC (RAM code)
# and MODULE_INC. Implementers edit only their own module.cmake, never this list (parallel work, no conflicts).
set(MODULE_SRC)
set(MODULE_NO_LTO_SRC)
set(MODULE_INC)
foreach(m scan keys usb vial hybrid)
  if(EXISTS ${CMAKE_SOURCE_DIR}/${m}/module.cmake)
    include(${CMAKE_SOURCE_DIR}/${m}/module.cmake)
  endif()
endforeach()
list(APPEND NO_LTO_SRC ${MODULE_NO_LTO_SRC})

add_executable(ikarosu-fw.elf ${PLATFORM_SRC} ${NO_LTO_SRC} ${CORE_SRC} ${RTOS_SRC} ${MODULE_SRC})
target_include_directories(ikarosu-fw.elf PRIVATE
  platform core ${GEN_DIR} ${FREERTOS}/include ${FREERTOS_PORT} ${MODULE_INC})
target_compile_definitions(ikarosu-fw.elf PRIVATE ${VARIANT_DEFINE})

set(CPU_FLAGS -mcpu=cortex-m0plus -mthumb)
target_compile_options(ikarosu-fw.elf PRIVATE
  ${CPU_FLAGS} -Os -g -std=gnu11 -ffunction-sections -fdata-sections -flto -ffreestanding -fno-common
  -Wall -Wextra)
set_source_files_properties(${NO_LTO_SRC} PROPERTIES COMPILE_OPTIONS "-fno-lto;-fno-builtin;-fno-tree-loop-distribute-patterns")
set_source_files_properties(${RTOS_SRC} PROPERTIES COMPILE_OPTIONS "-Wno-unused-parameter")
# The port's naked assembly keeps its literal pools next to the code only when compiled on its own.
set_source_files_properties(${FREERTOS_PORT}/portasm.c PROPERTIES COMPILE_OPTIONS "-fno-lto;-Wno-unused-parameter")
target_link_options(ikarosu-fw.elf PRIVATE
  ${CPU_FLAGS} -Os -flto -nostartfiles -nodefaultlibs -T${LDSCRIPT}
  -Wl,--gc-sections -Wl,-Map=${CMAKE_BINARY_DIR}/ikarosu-fw.map -Wl,--print-memory-usage)
target_link_libraries(ikarosu-fw.elf PRIVATE gcc)
set_target_properties(ikarosu-fw.elf PROPERTIES LINK_DEPENDS ${LDSCRIPT})

add_custom_command(TARGET ikarosu-fw.elf POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:ikarosu-fw.elf> ${CMAKE_BINARY_DIR}/ikarosu-fw.bin
  COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/check_ramcode.py $<TARGET_FILE:ikarosu-fw.elf>
  COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/fw_size.py $<TARGET_FILE:ikarosu-fw.elf> ${CMAKE_BINARY_DIR}/ikarosu-fw.bin
  VERBATIM)
