cmake_minimum_required(VERSION 3.13)
project(SBCSpeed C)

# SBC Speed: can this Mac encode Bluetooth audio while it does something else? It touches
# neither the driver nor the adapter. Output: build/SBCSpeed.bin
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED TRUE)
set(SBC ${CMAKE_CURRENT_SOURCE_DIR}/../vendor/btstack/3rd-party/bluedroid/encoder)

# -O2 because the speed is the answer; -fwrapv because the encoder shifts and adds past the
# sign bit and expects it to wrap.
add_compile_options(-O2 -fwrapv -Wno-multichar)

add_application(SBCSpeed
    sbc_bench.c
    sbc_bench_core.c
    ${SBC}/srce/sbc_analysis.c
    ${SBC}/srce/sbc_dct.c
    ${SBC}/srce/sbc_dct_coeffs.c
    ${SBC}/srce/sbc_enc_bit_alloc_mono.c
    ${SBC}/srce/sbc_enc_bit_alloc_ste.c
    ${SBC}/srce/sbc_enc_coeffs.c
    ${SBC}/srce/sbc_encoder.c
    ${SBC}/srce/sbc_packing.c
    sbc_bench.r
    TYPE     "APPL"
    CREATOR  "SBCs"
)
target_include_directories(SBCSpeed PRIVATE ${SBC}/include)
