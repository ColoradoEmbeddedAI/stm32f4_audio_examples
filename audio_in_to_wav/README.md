# audio_in_to_wav

Streams audio from the STM32F4 Discovery board's onboard MP45DT02 PDM
microphone over UART to a host Python script, which saves it as a `.wav`
file.

Bare-metal (no HAL/RTOS). Linker script, startup file, and `syscalls.c` are
copied from the [`simple_sine_led`](https://github.com/ColoradoEmbeddedAI/simple_sine_led)
sample (see "Provenance" below for the exact deltas); `src/hal.c/h`,
`src/pdm_mic.c/h`, and `src/main.c` are adapted from known-working code in an
earlier internal project. The PDM capture path (clocking, DMA, CIC filter) is
unchanged from that origin, but `pdm_mic.c/h`'s public API has since been
replaced with a plain monotonic sample counter — see the "Windowing model"
comment in `src/pdm_mic.h` for the current design, which lets a caller pick
any window size/overlap purely with its own arithmetic.

## Protocol

1. Board boots USART2 at 115200 baud, then reconfigures to **921600 baud**.
2. Board sends the ASCII sync marker `"START\r\n"`.
3. Board streams raw little-endian `int16_t` PCM samples **indefinitely**, at
   a fixed 16 kHz mono sample rate (not encoded in the stream — both sides
   assume it). The green LED (PD12) toggles every 500 ms as a heartbeat.
4. The host script reads a fixed `--duration` worth of samples and writes a
   standard WAV file.

## Building

Real hardware (I2S2/DMA PDM mic capture):
```
cmake --preset stm32
cmake --build --preset stm32
```

Renode (WAV-derived synthetic source — see "Renode" below):
```
cmake --preset stm32-renode
cmake --build --preset stm32-renode
```

Both produce `build/<preset>/firmware.elf` / `firmware.bin`. The Renode build
also runs `tools/wav_to_c_array.py` (with whichever Python 3 CMake finds) to
generate `build/stm32-renode/generated/synthetic_audio_data.h` from
`../testdata/sample.wav`. Don't put a copy in `src/generated/`: it would be
used instead of the generated one, here and in any other project that
compiles `src/synthetic_mic.c`.

## Flashing (real hardware)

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

Against real hardware, start the script, then press the board's black reset
button (the firmware sends its `START` marker only once, right after boot;
the script gives up after 10 s without it):
```
python3 tools/uart_to_wav.py --port /dev/ttyUSB0 --duration 10 --output out.wav
```

Expected output includes a peak/RMS sanity check:
- peak `< 10` → mic not producing signal (check PB10/PC3 wiring, or
  `PDM_GAIN_NUM`/`PDM_GAIN_SHIFT` in `src/pdm_mic.c`)
- peak `200`–`5000` → normal speech level, mic is working
- peak `> 30000` → clipping (lower `PDM_GAIN_NUM` or raise `PDM_GAIN_SHIFT`)

Play the result with `aplay out.wav` (Ubuntu), `afplay out.wav` (macOS), or
open it in Audacity or any audio player. `aplay` comes with
`sudo apt install alsa-utils`. On WSL2, a Windows player is easiest: copy
the file to Windows (`cp out.wav /mnt/c/Users/<you>/Downloads/`) and open
it there, or run `explorer.exe .` in the folder and double-click
`out.wav`.

## Renode

Renode has no PDM microphone model, so real mic capture cannot be emulated.
Instead, the `stm32-renode` build links `src/synthetic_mic.c` in place of
`src/pdm_mic.c` — it implements the identical `pdm_mic_init()`/
`pdm_mic_get_ring()`/`pdm_mic_samples_written()` interface (declared in
`src/pdm_mic.h`), but replays a WAV-derived PCM array
(`generated/synthetic_audio_data.h`, generated into the build directory at
build time) instead of reading real hardware.
`src/main.c` is unchanged between the two builds.

The default build embeds the first 6 seconds of `../testdata/sample.wav`
(a real captured sample, already 16 kHz mono) as the buffer's *compiled-in
capacity* — 96000 samples. That capacity is fixed at build time (see
"Changing the buffer capacity" below), but which WAV actually plays back is
selected separately, at Renode invocation time, with no rebuild:
`synthetic_audio_pcm_len` (a plain non-const global in `src/synthetic_mic.c`)
controls the loop point, and `renode/audio_in_demo.resc` overwrites both the
buffer contents and that length in-place via `sysbus LoadBinary` /
`sysbus WriteDoubleWord` right after `sysbus LoadELF`, before `start`.
This `LoadBinary` call is unconditional — it runs even if you launch the demo
with no overrides at all (falling back to `renode/default_synthetic_audio.bin`)
— so `sample.wav`'s actual sample *values* baked into
`synthetic_audio_data.h` are always replaced before anything plays them back;
only the array's compiled-in *capacity* (`SYNTHETIC_AUDIO_PCM_LEN`) matters to
the Renode flow. A real WAV is embedded there anyway (rather than arbitrary
filler) because `wav_to_c_array.py` is the same general WAV→array conversion
tool used for genuine playback elsewhere, and because it keeps the ELF
producing recognizable audio (not silence) if it's ever booted directly in
Renode/GDB without going through this script.

The easiest way to use this is the one-command wrapper, which converts a WAV
and launches Renode in one step:
```
python3 tools/run_audio_in_demo.py --wav /path/to/reference.wav
```
Then, in another terminal:
```
python3 tools/uart_to_wav.py --tcp localhost:3456 --duration 3 --output out.wav
```
`out.wav` should closely match `/path/to/reference.wav` — the file just
injected above, *not* the compile-time default described earlier (that
default's sample values never survive to be played, as explained above).
"Closely" rather than "exactly", for three reasons:
- **Lossy format conversion**: `wav_to_pcm_bin.py` downmixes to mono
  (`audioop.tomono`, averaging channels) and resamples to 16 kHz
  (`audioop.ratecv`) if the reference isn't already in that format.
- **Truncation**: the reference is truncated to the buffer's compiled-in
  capacity before injection, and separately `out.wav` is truncated to
  whatever `--duration` was requested.
- **Looping**: if `--duration` asks for more audio than got injected,
  `synthetic_mic.c` wraps back to the start (`src_read_idx` modulo the
  injected sample count) instead of going silent, so `out.wav` will contain
  the clip followed by it repeating.

To do the same thing by hand instead of via the wrapper (e.g. to reuse a
pre-converted `.bin` across multiple runs):
```
python3 tools/wav_to_pcm_bin.py /path/to/reference.wav \
    --output /tmp/injected.bin --max-samples 96000
renode --disable-gui \
    -e '$pcm_file = @/tmp/injected.bin' \
    -e '$pcm_samples = 16000' \
    -e 's @renode/audio_in_demo.resc'
```
`$pcm_samples` must equal the actual number of samples written (i.e. the
`.bin` file size in bytes / 2), not necessarily the full buffer capacity —
a shorter clip just loops sooner. Running `renode renode/audio_in_demo.resc`
directly with no overrides falls back to the committed default
(`renode/default_synthetic_audio.bin`, a pre-converted copy of the same WAV
baked into flash, kept in sync with the generated header).

### Changing the buffer capacity

The 96000-sample/6-second capacity itself is still a compile-time constant
(`SYNTHETIC_AUDIO_PCM_LEN` in the generated header, set by the
`SYNTHETIC_AUDIO_SECONDS` CMake cache variable) — no reference WAV can exceed
it without a rebuild. To raise it (e.g. for longer clips):
```
cmake --preset stm32-renode -DSYNTHETIC_AUDIO_SECONDS=10
cmake --build --preset stm32-renode
```
The cache variable sticks; run `cmake --preset stm32-renode
-DSYNTHETIC_AUDIO_SECONDS=6` to go back. Every WAV played back afterward, up
to the new capacity, still needs no further rebuild. To also make the
no-override fallback (`renode/default_synthetic_audio.bin`) fill the larger
buffer, regenerate it with a matching sample count:
```
python3 tools/wav_to_pcm_bin.py ../testdata/sample.wav \
    --output renode/default_synthetic_audio.bin --max-samples 160000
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
| `tools/uart_to_wav.py` | Host-side capture. Reads the raw 16 kHz/mono `int16` PCM stream the firmware sends (after the `"START\r\n"` marker) from a serial port or a Renode UART/TCP bridge, records `--duration` seconds, and writes a WAV. Prints a peak/RMS sanity check. | `python3 tools/uart_to_wav.py --port /dev/ttyUSB0 --duration 10 --output out.wav` (macOS: `--port /dev/cu.usbserial-…`)<br>`python3 tools/uart_to_wav.py --tcp localhost:3456 --duration 3 --output out.wav` |
| `tools/clip_wav.py` | Cuts a sub-clip out of a WAV by start time and length. Preserves the input's rate/width/channels exactly — no resampling or format conversion. Handy for pulling one 1-second window out of a longer capture. | `python3 tools/clip_wav.py capture.wav --start 1.5 --length-ms 1000 --output clip.wav` |
| `tools/wav_to_c_array.py` | Build-time converter: turns a WAV into `synthetic_audio_data.h` (mono/16-bit/16 kHz C array) used by `src/synthetic_mic.c` in the Renode build. The `stm32-renode` build runs it for you. `--seconds` sets the compiled-in buffer capacity; the input WAV is optional (omit for an all-zero array of that size). Creates the output's directory. | `python3 tools/wav_to_c_array.py ../testdata/sample.wav --output /tmp/synthetic_audio_data.h --seconds 6` |
| `tools/wav_to_pcm_bin.py` | Runtime converter: same mono/16-bit/16 kHz conversion, but emits a raw little-endian `int16` `.bin` that `renode/audio_in_demo.resc` injects into an already-built `firmware.elf` via `sysbus LoadBinary`. `--max-samples` must not exceed `SYNTHETIC_AUDIO_PCM_LEN`. | `python3 tools/wav_to_pcm_bin.py ../testdata/sample.wav --output /tmp/injected.bin --max-samples 96000` |
| `tools/run_audio_in_demo.py` | One-command wrapper around the two above plus Renode: reads the ELF's buffer capacity, converts `--wav` with `wav_to_pcm_bin.py`, and launches `renode/audio_in_demo.resc` with the injection overrides — no firmware rebuild. | `python3 tools/run_audio_in_demo.py --wav ../testdata/sample_1s.wav` |

## Debugging with GDB

```
# terminal 1: start OpenOCD as a GDB server
cmake --build --preset stm32 --target debug
# (equivalent to: openocd -f interface/stlink.cfg -f target/stm32f4x.cfg -c "transport select hla_swd")

# terminal 2: connect GDB
gdb-multiarch build/stm32/firmware.elf       # Ubuntu / WSL2
# arm-none-eabi-gdb build/stm32/firmware.elf # macOS
(gdb) target remote :3333
(gdb) monitor reset halt
(gdb) break pdm_mic_init
(gdb) continue
(gdb) break DMA1_Stream3_IRQHandler
(gdb) continue
(gdb) print pcm_write_idx
(gdb) print/x DMA1->LISR
```

If the board hangs in `Default_Handler` (e.g. after a bad register write),
inspect the captured fault context:
```
(gdb) info registers r1 r2 r3
```
`r1` = PC at fault, `r2` = LR at fault, `r3` = CFSR. Resolve the faulting
address with:
```
arm-none-eabi-addr2line -e build/stm32/firmware.elf 0x<r1>
```
Common CFSR values: `0x00080000` = NOCP (FPU not enabled — shouldn't happen,
Reset_Handler enables it first), `0x00020000` = UNALIGNED, `0x00000001` =
IACCVIOL.

## Provenance / documented edits

- `stm32f407.ld`, `startup_stm32f407.s`: copied from `simple_sine_led`
  with two additions (see comments in each file for details):
  - a `.ccmram` (NOLOAD) output section, 64 KB at `0x10000000`, for
    `pdm_mic.c`'s/`synthetic_mic.c`'s PCM ring buffer.
  - a real (non-weak) vector table entry for `DMA1_Stream3_IRQHandler`
    (IRQ 14) — `simple_sine_led`'s startup file only wires `SysTick_Handler`
    and lets every other IRQ fall through to `Default_Handler`.
- `syscalls.c`, `arm-none-eabi.cmake`: copied unmodified from
  `simple_sine_led`.
- `src/hal.c/h`, `src/pdm_mic.c/h`: adapted from an earlier internal
  project.
- `src/stm32f407.h`: new for this project.
- `src/synthetic_mic.c`, `tools/wav_to_c_array.py`, `renode/`: new for this
  project.
- `src/synthetic_mic.c`'s `synthetic_audio_pcm_len` (a non-const global, not
  the `synthetic_audio_pcm` buffer itself), `tools/wav_to_pcm_bin.py`,
  `tools/run_audio_in_demo.py`, `renode/default_synthetic_audio.bin`, and the
  `sysbus LoadBinary`/`WriteDoubleWord`/`AddHook` lines in
  `renode/audio_in_demo.resc`: added so a single compiled `firmware.elf` can
  replay any reference WAV selected at Renode invocation time (see "Renode"
  above), instead of requiring a rebuild per WAV. `synthetic_audio_pcm_len`
  is deliberately not `const`/`static` so it has a stable ELF symbol; it
  lives in `.data` (RAM), so `audio_in_demo.resc` can't just poke it before
  `start` — Reset_Handler's flash-to-RAM `.data` copy would immediately
  clobber it — hence the `AddHook` at `pdm_mic_init()` entry, which applies
  the override after that copy runs but before anything reads the variable.
