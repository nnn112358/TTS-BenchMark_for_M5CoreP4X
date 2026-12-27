file(GLOB SAAN_OJT "src/openjtalk/*.c")

set(SAAN_SRCS
    "src/saanotts.c"
    "src/saanotts_stream.c"
    "src/fft.c"
    "src/saanotts_int8.c"
    "src/g2p.c"
    "src/line.c"
    "src/split.c"
    "src/jdict.c"
    "src/accent.c"
    "src/njd_rules.c"
    "src/label_ids.c"
    "src/oj_heap_psram.c"
    "src/saan_kanji.c"
    ${SAAN_OJT}
)

if(CONFIG_IDF_TARGET_ESP32P4)
    list(APPEND SAAN_SRCS "src/saan_pie_p4.S")
endif()

idf_component_register(
    SRCS ${SAAN_SRCS}
    INCLUDE_DIRS "src" "src/openjtalk"
    REQUIRES esp_common heap
)

target_compile_definitions(${COMPONENT_LIB} PUBLIC
    CHARSET_UTF_8
    SAAN_KANJI=1
    SAAN_INT8_ACT=1
    SAAN_PIE=1
    LABEL_IDS_EXTERNAL_SCRATCH=1
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE
    SAAN_PORT_HEADER="saan_port_esp32.h"
)

# Redirect Open JTalk temporary allocations to PSRAM (without touching openjtalk/*.c)
set_source_files_properties(${SAAN_OJT} PROPERTIES
    COMPILE_OPTIONS "-include;${CMAKE_CURRENT_LIST_DIR}/src/oj_heap_psram.h"
)

target_compile_options(${COMPONENT_LIB} PRIVATE -O3)
