Requires setup [1B](https://github.com/ColoradoEmbeddedAI/setup/blob/main/parts/1B-arm-toolchain-and-renode.md) ([1D](https://github.com/ColoradoEmbeddedAI/setup/blob/main/parts/1D-stm32f4-discovery-board.md) if using the board) ([setup v2](https://github.com/ColoradoEmbeddedAI/setup))

# stm32f4_audio_examples

Two bare-metal audio examples for the STM32F4 Discovery board:

- **`audio_in_to_wav/`** — Streams audio from the onboard MP45DT02 PDM
  microphone over UART to a host Python script, which saves it as a `.wav`
  file.
- **`wav_to_audio_out/`** — Streams a `.wav` file from the host over UART to
  the board, which plays it out through the onboard CS43L22 codec.

See the README.md of each for more information.
