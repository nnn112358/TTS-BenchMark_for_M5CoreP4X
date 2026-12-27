idf_component_register(
    SRCS
        "main.cpp"
        "engines/suite.cpp"
        "engines/sano.cpp"
        "engines/nonki.cpp"
        "engines/chibi.cpp"
        "engines/koyori.cpp"
        "engines/mame.cpp"
        "engines/kome.cpp"
        "ui.cpp"
        "serial_proto.cpp"
        "net_http.cpp"
    INCLUDE_DIRS "."
    REQUIRES
        asset_pack
        chibi
        saanotts
        nonkitts
        koyori_nano
        kana_c_mini
        mame_tts
        kome_tts
        kome_tts_kyoro
        m5unified
        esp_timer
        esp_psram
        driver
        esp_eth
        esp_netif
        esp_event
        esp_http_server
)

target_compile_options(${COMPONENT_LIB} PRIVATE -O3)
