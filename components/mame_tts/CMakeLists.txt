# SPDX-License-Identifier: Apache-2.0
file(GLOB MAME_INTERNAL_CPP "src/internal/*.cpp")
set(MAME_SRCS
    "src/mame_tts.cpp"
    ${MAME_INTERNAL_CPP}
)
if(CONFIG_IDF_TARGET_ESP32P4)
    list(APPEND MAME_SRCS "src/internal/simd_esp32p4.S")
endif()

idf_component_register(
    SRCS ${MAME_SRCS}
    INCLUDE_DIRS "src"
    REQUIRES esp_timer
    PRIV_REQUIRES heap
)

target_compile_options(${COMPONENT_LIB} PRIVATE -O2 $<$<COMPILE_LANGUAGE:CXX>:-fno-math-errno>)
if(NOT CONFIG_MAME_TTS_SIMD)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MAME_TTS_NO_SIMD)
endif()
