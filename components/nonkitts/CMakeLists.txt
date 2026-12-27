idf_component_register(
    SRCS
        "src/nonkitts.c"
        "src/nonkitts_stream.c"
        "src/fft.c"
        "src/nonkitts_int8.c"
        "src/mora_f0.c"
        "src/pred_feats.c"
        "src/g2p.c"
        "src/nk_jdict.c"
        "src/nk_label_ids.c"
        "src/nonki_kanji.c"
        "src/nonki_pcm.c"
    INCLUDE_DIRS "src"
    REQUIRES saanotts esp_common heap
)

target_compile_definitions(${COMPONENT_LIB} PUBLIC
    CHARSET_UTF_8
    NONKI_KANJI=1
    NONKI_INT8_ACT=1
    NONKI_PIE=1
    NONKI_DEC_HEAD=256
    NONKI_G_EXCITE=1
    NONKI_S_V=1.04f
    NONKI_ARENA_BYTES=174080
    NONKI_HEAD_EXT=1
    NONKI_DEC_OC=1
    NONKI_DEC_DWOC=1
    NONKI_OC_QPAR=1
    NONKI_MEM_HEAD_PF=8
    NONKI_TAIL_PAUSE=0
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE
    NONKI_PORT_HEADER="nonki_port_esp32.h"
)

target_compile_options(${COMPONENT_LIB} PRIVATE -O3)
