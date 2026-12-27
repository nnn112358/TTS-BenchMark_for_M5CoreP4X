idf_component_register(
    SRCS "src/kome_tts.cpp"
    INCLUDE_DIRS "include"
    REQUIRES chibi mame_tts esp_timer heap
)
target_compile_options(${COMPONENT_LIB} PRIVATE -O3 -ffp-contract=off)
