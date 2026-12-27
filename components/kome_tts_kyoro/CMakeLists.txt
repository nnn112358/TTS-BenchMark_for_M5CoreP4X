# SPDX-License-Identifier: Apache-2.0
idf_component_register(
    SRCS
        "src/kome_tts.cpp"
        "src/internal/cnn.cpp"
        "src/internal/kernels.cpp"
        "src/internal/port.cpp"
        "src/internal/reader.cpp"
        "src/internal/tensors.cpp"
        "src/internal/text.cpp"
        "src/internal/vocoder.cpp"
        "src/internal/voice.cpp"
        "src/internal/words.cpp"
        "src/internal/yomi.cpp"
        "src/internal/simd_esp32p4.S"
    INCLUDE_DIRS "src"
    REQUIRES esp_timer
    PRIV_REQUIRES heap
)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 $<$<COMPILE_LANGUAGE:CXX>:-fno-math-errno>)
