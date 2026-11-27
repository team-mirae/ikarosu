target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/pfu_proto.c"
    "${CMAKE_CURRENT_LIST_DIR}/pfu_usb.c"
    "${CMAKE_CURRENT_LIST_DIR}/ikarosu_diag.c"
    "${CMAKE_CURRENT_LIST_DIR}/ikarosu_calib.c"
    "${CMAKE_CURRENT_LIST_DIR}/ikarosu_tide.c"
    "${CMAKE_CURRENT_LIST_DIR}/ikarosu_ansi.c"
)
