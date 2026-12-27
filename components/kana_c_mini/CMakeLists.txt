idf_component_register(
    SRCS
        "src/kcm_jdict.c"
        "src/kana_c.c"
        "src/kana_num.c"
        "src/kana_speech.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_partition
)
target_compile_features(${COMPONENT_LIB} PUBLIC c_std_99)
set_source_files_properties("src/kcm_jdict.c" PROPERTIES COMPILE_OPTIONS "-O2")
