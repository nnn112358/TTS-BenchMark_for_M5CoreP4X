idf_component_register(
    SRCS
        "src/koyori.cpp"
        "src/frontend/reading.cpp"
    INCLUDE_DIRS "src"
    REQUIRES saanotts
)
target_compile_options(${COMPONENT_LIB} PRIVATE -O3)
