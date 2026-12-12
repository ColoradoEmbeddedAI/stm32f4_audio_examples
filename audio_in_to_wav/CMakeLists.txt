# Build system copied from ../../simple_sine_led/CMakeLists.txt (CMake + Ninja,
# no Makefile), adapted for this project's source layout and to add the
# MIC_SOURCE option (real hardware vs. Renode synthetic-mic build).

cmake_minimum_required(VERSION 3.20)
project(audio_in_to_wav C ASM)

# ── Mic source selection ────────────────────────────────────────────────────
# "real"      -> src/pdm_mic.c        (I2S2/DMA capture from the onboard mic)
# "synthetic" -> src/synthetic_mic.c  (WAV-derived playback, for Renode --
#                Renode has no PDM microphone model; see renode/README.md)
set(MIC_SOURCE "real" CACHE STRING "Audio source: real or synthetic")
set_property(CACHE MIC_SOURCE PROPERTY STRINGS real synthetic)

if(MIC_SOURCE STREQUAL "real")
    set(MIC_SRC src/pdm_mic.c)
elseif(MIC_SOURCE STREQUAL "synthetic")
    set(MIC_SRC src/synthetic_mic.c)
else()
    message(FATAL_ERROR "MIC_SOURCE must be 'real' or 'synthetic', got: ${MIC_SOURCE}")
endif()

# ── Compiler flags ─────────────────────────────────────────────────────────
set(CPU_FLAGS "-mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard")

set(CMAKE_C_FLAGS
    "${CPU_FLAGS} -Os -g -ffunction-sections -fdata-sections -Wall -Wextra -ffreestanding"
    CACHE STRING "" FORCE)
set(CMAKE_ASM_FLAGS
    "${CPU_FLAGS}"
    CACHE STRING "" FORCE)

# ── Firmware target ────────────────────────────────────────────────────────
add_executable(firmware.elf
    startup_stm32f407.s
    syscalls.c
    src/main.c
    src/hal.c
    ${MIC_SRC}
)

target_include_directories(firmware.elf PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)

# ── Synthetic-mic buffer (Renode build only) ───────────────────────────────
# synthetic_mic.c includes "generated/synthetic_audio_data.h". It is
# generated into the build directory, never into src/generated/: a header
# there would shadow the one any other project compiling synthetic_mic.c
# generates for itself (a quote-include looks next to the including file
# first). SYNTHETIC_AUDIO_SECONDS is the buffer's compiled-in capacity.
if(MIC_SOURCE STREQUAL "synthetic")
    set(SYNTHETIC_AUDIO_SECONDS 6 CACHE STRING
        "Compiled-in synthetic-mic buffer capacity, in seconds (Renode build)")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)

    if(EXISTS ${CMAKE_SOURCE_DIR}/src/generated/synthetic_audio_data.h)
        message(WARNING
            "${CMAKE_SOURCE_DIR}/src/generated/synthetic_audio_data.h exists and "
            "will be used instead of the generated header. Delete it.")
    endif()

    set(SYNTHETIC_AUDIO_WAV ${CMAKE_SOURCE_DIR}/../testdata/sample.wav)
    set(SYNTHETIC_AUDIO_HDR ${CMAKE_BINARY_DIR}/generated/synthetic_audio_data.h)
    add_custom_command(
        OUTPUT ${SYNTHETIC_AUDIO_HDR}
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/wav_to_c_array.py
            ${SYNTHETIC_AUDIO_WAV}
            --output ${SYNTHETIC_AUDIO_HDR}
            --seconds ${SYNTHETIC_AUDIO_SECONDS}
        DEPENDS ${CMAKE_SOURCE_DIR}/tools/wav_to_c_array.py ${SYNTHETIC_AUDIO_WAV}
        COMMENT "Generating generated/synthetic_audio_data.h (${SYNTHETIC_AUDIO_SECONDS} s)"
        VERBATIM
    )
    target_sources(firmware.elf PRIVATE ${SYNTHETIC_AUDIO_HDR})
    target_include_directories(firmware.elf PRIVATE ${CMAKE_BINARY_DIR})
endif()

# ── Linker flags ───────────────────────────────────────────────────────────
target_link_options(firmware.elf PRIVATE
    -nostartfiles
    -specs=nano.specs
    -T${CMAKE_SOURCE_DIR}/stm32f407.ld
    -Wl,--gc-sections
    -Wl,-Map=${CMAKE_BINARY_DIR}/firmware.map
)

target_link_libraries(firmware.elf PRIVATE c m gcc)

# ── Post-build: binary image and size report ───────────────────────────────
add_custom_command(TARGET firmware.elf POST_BUILD
    COMMAND arm-none-eabi-objcopy -O binary firmware.elf firmware.bin
    COMMENT "Generating firmware.bin"
)
add_custom_command(TARGET firmware.elf POST_BUILD
    COMMAND arm-none-eabi-size firmware.elf
    COMMENT "Firmware size:"
)

# ── Helper targets ─────────────────────────────────────────────────────────

add_custom_target(flash
    COMMAND openocd
        -f interface/stlink.cfg
        -f target/stm32f4x.cfg
        -c "transport select hla_swd"
        -c "program ${CMAKE_BINARY_DIR}/firmware.bin 0x08000000 verify reset exit"
    DEPENDS firmware.elf
    COMMENT "Flashing firmware via OpenOCD (chip runs after)"
    USES_TERMINAL
)

add_custom_target(debug
    COMMAND openocd
        -f interface/stlink.cfg
        -f target/stm32f4x.cfg
        -c "transport select hla_swd"
    DEPENDS firmware.elf
    COMMENT "Starting OpenOCD GDB server on :3333 (Ctrl-C to stop)"
    USES_TERMINAL
)

add_custom_target(disasm
    COMMAND arm-none-eabi-objdump -d -S ${CMAKE_BINARY_DIR}/firmware.elf
    DEPENDS firmware.elf
    COMMENT "Disassembly:"
    USES_TERMINAL
)
