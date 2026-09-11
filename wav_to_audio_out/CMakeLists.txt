# Build system copied from ../../simple_sine_led/CMakeLists.txt (CMake + Ninja,
# no Makefile), adapted for this project's source layout.

cmake_minimum_required(VERSION 3.20)
project(wav_to_audio_out C ASM)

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
    src/uart_rx.c
    src/audio_out.c
)

target_include_directories(firmware.elf PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)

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
