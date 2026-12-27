set(corvelis_root "${CMAKE_CURRENT_LIST_DIR}/../third_party/corvelis")
set(work_dir "${CMAKE_CURRENT_LIST_DIR}/../work")

idf_component_register(
    SRCS
        "main.cpp"
        "model.S"
        "${corvelis_root}/core/tts.cpp"
        "${corvelis_root}/core/synth.cpp"
        "${corvelis_root}/lzma/LzmaDec.c"
    INCLUDE_DIRS
        "."
        "${corvelis_root}"
        "${corvelis_root}/core"
        "${work_dir}/p4"
        "${work_dir}"
    REQUIRES
        esp_partition
        spi_flash
        esp_timer
        esp_eth
        esp_netif
        esp_event
        esp_http_server
        esp_psram
        driver
        m5stack__m5unified
        m5stack__m5gfx
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE CHIBI_YOMI=1 STACKCHAN_COREP4X=1)
target_compile_options(${COMPONENT_LIB} PRIVATE -O3 -ffast-math -fno-math-errno)

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    set_source_files_properties(model.S PROPERTIES
        OBJECT_DEPENDS "${work_dir}/model.lzma;${work_dir}/decoder.bin;${work_dir}/voice.h")
endif()
