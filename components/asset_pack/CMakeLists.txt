idf_component_register(
    SRCS "src/asset_pack.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_partition esp_rom heap
)
target_compile_options(${COMPONENT_LIB} PRIVATE -O3)
