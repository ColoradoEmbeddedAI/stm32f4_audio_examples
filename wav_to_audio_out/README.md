# wav_to_audio_out

Streams a `.wav` file from the host over UART to the STM32F4 Discovery
board, which plays it out through the onboard CS43L22 codec (headphone or
speaker output, whichever is connected).

Bare-metal (no HAL/RTOS). The wire protocol and buffering here are new
design, built on a proven hand-rolled (non-BSP) CS43L22/I2S3 register
sequence from an earlier internal project. Linker script, startup file, and
`syscalls.c` are copied from the
[`simple_sine_led`](https://github.com/ColoradoEmbeddedAI/simple_sine_led)
sample (see "Provenance" below for the exact deltas).

## Protocol

1. Board boots USART2 at 115200 baud, then reconfigures to **921600 baud**.
2. Board sends the ASCII sync marker `"START\r\n"`.
3. Board immediately sends 8 initial ACK bytes (`0x06`, one per
   `UART_RX_WINDOW_BYTES` of its empty 32 KB ring buffer) so the host can
   start sending without waiting on a round trip.
4. Host sends a 4-byte little-endian `uint32` **total sample count** header.
5. Host streams mono/16-bit/16 kHz PCM data, respecting **credit-based flow
   control**: it may only send `UART_RX_WINDOW_BYTES` (4096) bytes for each
   ACK byte (`0x06`) it has received and not yet spent. The board sends one
   more ACK every time its playback DMA ISR frees a window's worth of ring
   space (every 2,048 samples, which is 128 ms of audio played). This exists because UART
   can push data ~3x faster than 16 kHz/16-bit real-time playback consumes
   it — without flow control the board's ring buffer would overflow.
6. Once all `total_samples` samples have been played, the board outputs
   silence and switches its LED heartbeat from a green blink to all four
   LEDs blinking together.

See `src/uart_rx.h` for the full design rationale (why interrupt-driven UART
RX rather than DMA, why CCM RAM, why the credit counters are lock-free).

## Building

```
cmake --preset stm32
cmake --build --preset stm32
```

## Flashing

```
cmake --build --preset stm32 --target flash
```
or directly:
```
openocd -f interface/stlink.cfg -f target/stm32f4x.cfg \
    -c "transport select hla_swd" \
    -c "program build/stm32/firmware.bin 0x08000000 verify reset exit"
```

## Running

The Python tools need the virtual environment that has pyserial (setup
part 1D). Activate it first, in every new terminal:
```
source ~/venvs/serial/bin/activate        # if you installed pyserial there (setup 1D, step 4)
source ~/executorch/et-env/bin/activate   # if you installed it into et-env instead
```
Use whichever environment you ran `pip install pyserial==3.5` in. If you
did part 1D before part 1C (the course order), that is `~/venvs/serial`:
et-env has pyserial only if you also installed it there (setup 1C, end of
step 10). `python3 -c "import serial"` tells you whether the active
environment has it.
(On macOS, the system `python3` is Apple's Python 3.9, which has no
pyserial.)

The USB-UART adapter is usually `/dev/ttyUSB0` on Ubuntu/WSL2 and
`/dev/cu.usbserial-<something>` on macOS. `python3 -m serial.tools.list_ports -v`
lists the ports.

Start the script, then press the board's black reset button (the firmware
sends its `START` marker only once, right after boot; the script gives up
after 10 s without it):
```
python3 tools/wav_to_uart.py ../testdata/sample.wav --port /dev/ttyUSB0
```

Any input WAV is automatically converted to mono/16-bit/16 kHz PCM before
sending (the sample rate the firmware's I2S3 clock divider is fixed to).
The script prints progress dots and reports success once the whole file has
been streamed and ACKed. Playback should be audible on the board's
headphone/speaker output for the duration of the file, plus the small
amount still buffered in the ring at the moment the script finishes
sending.

Converting needs the stdlib `audioop` module (not needed for a WAV that is
already 16 kHz mono 16-bit, like the ones in `../testdata/`). It was removed
in Python 3.13; if it isn't available, the script tells you to pre-convert
with:
```
ffmpeg -i some_song.wav -ar 16000 -ac 1 -sample_fmt s16 converted.wav
```

## Renode

`renode/audio_out_demo.resc` runs this firmware under Renode with two layers
of support:

1. **Boot/init smoke test**: `renode/CS43L22.cs` stubs the CS43L22's I2C
   control registers so `audio_out_init()`'s anti-click/power-up sequence
   completes instead of hanging.
2. **DMA-driven sample capture**: `renode/SPI3_I2S_TX.cs` replaces the stock
   `spi3` peripheral (see `renode/spi3_override.repl` for why a plain repl
   override can't do this) with a model that also supports 16-bit bus
   access -- the stock `SPI.STM32SPI` model only supports 32-bit access and
   silently drops the 16-bit writes DMA1 Stream5 issues (`PSIZE=HalfWord`),
   logging `"Attempted Word write isn't supported by the peripheral"` and
   nothing else. The replacement captures every sample written to `SPI3->DR`
   to `/tmp/audio_out_capture.raw`, which `renode/wav_capture_to_wav.py`
   wraps into a real `.wav`.

**Known limitation, found during testing (both points confirmed against
Renode 1.16.1's actual source, `renode/renode-infrastructure` on GitHub)**:

- This firmware is interrupt-heavy (a byte-at-a-time USART2 RXNE ISR at
  921600 baud, plus a DMA1 Stream5 ISR driving audio processing), and
  Renode's emulation of it runs dramatically slower than real-time --
  confirmed by watching the raw TCP bridge directly: after the initial 8
  primed ACK credits (which cover the first ~1 second of audio and arrive
  almost instantly), *no* further credits appeared even after 120+
  real-world seconds of waiting in one test, and a full CS43L22 init
  completing plus a small amount of captured audio took several real-world
  minutes in another. The mechanism is correct -- it isn't stuck in an
  actual infinite loop, it's just slow -- but this makes Renode impractical
  for verifying anything beyond a clip short enough to fit inside the
  initial 32 KB credit burst (`UART_RX_RING_BYTES`, ~1 second of 16 kHz/
  16-bit mono audio) without a very long wait. Disabling the
  commented-out `logLevel -1 sysbus.i2c1.cs43l22` debug line in
  `audio_out_demo.resc` (left in for manual debugging) helps somewhat,
  since per-register I2C logging adds real overhead, but does not
  eliminate the gap.
- **The captured audio is always silence, never real streamed samples.**
  Renode's `STM32DMA` model performs an entire memory-to-peripheral
  transfer as one instantaneous bulk copy the instant `DMA_SxCR.EN` is set
  (`Stream.HandleEnable()` -> `PerformTransfer()`), and has no
  circular-mode reload at all -- `CIRC` is a `WithTaggedFlag` stub with no
  behavioral effect. Real hardware relies on `CIRC` auto-reload to keep
  re-arming the stream so `DMA1_Stream5_IRQHandler` can keep refilling
  `dac_buf` with newly-arrived samples; Renode's model transfers once and
  then stops permanently. Since `audio_out_init()` only calls
  `DMA_SCR_EN` once (per the CIRC-mode design real hardware requires), the
  only data DMA1 Stream5 ever moves is whatever was in `dac_buf` at that
  moment -- the pre-fill silence loop, not real audio. Fixing this would
  mean forking `STM32DMA.cs` itself to implement incremental,
  interrupt-paced circular transfers; out of scope here (see
  `SPI3_I2S_TX.cs`'s header comment for the full trace of how this was
  root-caused).

Run it:
```
renode renode/audio_out_demo.resc  --disable-gui
```
Then, in another terminal (`../testdata/sample_1s.wav` is a 1 second clip,
short enough to fit inside the initial credit burst -- be patient, even this
may take a minute or more of real time to fully play through in emulation):
```
python3 tools/wav_to_uart.py ../testdata/sample_1s.wav --tcp localhost:3456

# After it finished running
python3 renode/wav_capture_to_wav.py --output captured.wav
```

## Python tools (reference)

All scripts are pure standard library (Python 3, `wave` + `audioop`; `pyserial`
only for `--port`, installed by [setup part 1D](https://github.com/ColoradoEmbeddedAI/setup/blob/main/parts/1D-stm32f4-discovery-board.md) — see "Running" for the venv to
activate). Run them from the project root. `audioop` is only needed to
convert a WAV that isn't already 16 kHz mono 16-bit, and was removed in
Python 3.13 — for such a WAV, use Python 3.12 or pre-convert it
(`ffmpeg -i in.wav -ar 16000 -ac 1 -sample_fmt s16 out.wav`).

| Script | What it does | Usage |
|--------|--------------|-------|
| `tools/wav_to_uart.py` | Host-side sender. Converts any WAV to mono/16-bit/16 kHz PCM, waits for the board's `"START\r\n"`, sends the 4-byte sample-count header, then streams PCM while honouring the board's credit-based (`0x06` ACK) flow control. Works against a serial port or a Renode UART/TCP bridge. | `python3 tools/wav_to_uart.py ../testdata/sample.wav --port /dev/ttyUSB0` (macOS: `--port /dev/cu.usbserial-…`)<br>`python3 tools/wav_to_uart.py ../testdata/sample_1s.wav --tcp localhost:3456` |
| `renode/wav_capture_to_wav.py` | Post-processes the Renode demo output: wraps the raw PCM that `audio_out_demo.resc`'s `SPI3->DR` write hook dumped (stereo, interleaved L/R, 16-bit, 16 kHz) into a real `.wav` for listening or diffing against the source. | `python3 renode/wav_capture_to_wav.py --output captured.wav`<br>`python3 renode/wav_capture_to_wav.py --input /tmp/audio_out_capture.raw --output captured.wav` |

## Debugging with GDB

```
# terminal 1: start OpenOCD as a GDB server
cmake --build --preset stm32 --target debug

# terminal 2: connect GDB
gdb-multiarch build/stm32/firmware.elf       # Ubuntu / WSL2
# arm-none-eabi-gdb build/stm32/firmware.elf # macOS
(gdb) target remote :3333
(gdb) monitor reset halt
(gdb) break audio_out_init
(gdb) continue
(gdb) break DMA1_Stream5_IRQHandler
(gdb) continue
(gdb) print samples_played
(gdb) print total_samples
(gdb) print credits_generated
```

To watch the credit/ring-buffer state while streaming:
```
(gdb) break uart_rx_service
(gdb) continue
(gdb) print rx_write_idx
(gdb) print rx_read_idx
```

If the board hangs in `Default_Handler` (e.g. a bad I2C/I2S/DMA register
write), inspect the captured fault context:
```
(gdb) info registers r1 r2 r3
```
`r1` = PC at fault, `r2` = LR at fault, `r3` = CFSR. Resolve the faulting
address with:
```
arm-none-eabi-addr2line -e build/stm32/firmware.elf 0x<r1>
```
Common CFSR values: `0x00080000` = NOCP (FPU not enabled — shouldn't
happen, Reset_Handler enables it first), `0x00020000` = UNALIGNED,
`0x00000001` = IACCVIOL. A CS43L22 that never makes sound but doesn't fault
is usually an I2C wiring/ack issue — set a breakpoint on `cs43_write` in
`src/audio_out.c` and step through the anti-click/power-up sequence.

## Provenance / documented edits

- `stm32f407.ld`, `startup_stm32f407.s`: copied from `simple_sine_led`
  with two additions (see comments in each file for details):
  - a `.ccmram` (NOLOAD) output section, 64 KB at `0x10000000`, for
    `src/uart_rx.c`'s RX ring buffer.
  - real (non-weak) vector table entries for `DMA1_Stream5_IRQHandler`
    (IRQ 16, I2S3 playback DMA) and `USART2_IRQHandler` (IRQ 38, RX ring) —
    `simple_sine_led`'s startup file only wires `SysTick_Handler` and lets
    every other IRQ fall through to `Default_Handler`.
- `syscalls.c`, `arm-none-eabi.cmake`: copied unmodified from
  `simple_sine_led`.
- `src/stm32f407.h`: copied from an earlier internal project with one
  addition, `USART_CR1_RXNEIE` (that project never enabled the USART2 RX
  interrupt).
- `src/hal.c/h`: copied from the same project with one addition,
  `uart_write_bytes()` (raw byte send, needed for ACK bytes).
- `src/audio_out.c/h`: adapted from the same project — same
  CS43L22/I2C1/I2S3/DMA1-Stream5 register sequence, plus PLLI2S startup
  (the original relied on a mic init routine this project doesn't have) and
  a `fill_dac_buf()` that pulls from `uart_rx.c`'s ring instead
  of a mic delay ring, with silence-padding and an end-of-stream flag.
- `src/uart_rx.c/h`, `src/main.c`, `tools/wav_to_uart.py`: new for this
  project.
- `renode/CS43L22.cs`, `renode/stm32f4_discovery_audio.repl`: carried over
  from earlier internal Renode experiments. `CS43L22.cs`
  needed a `FinishTransmission()` method added — without it, it failed to
  compile at all under Renode 1.16.1's `II2CPeripheral` interface. The repl
  gained the same CCM RAM/SysTick/memory-size fixes as
  `../audio_in_to_wav/renode/stm32f4_discovery_full.repl`.
- `renode/audio_out_demo.resc`, `renode/wav_capture_to_wav.py`,
  `renode/SPI3_I2S_TX.cs`, `renode/spi3_override.repl`: new for this project
  (see "Renode" above for the sample-capture mechanism and its two known
  limitations).
