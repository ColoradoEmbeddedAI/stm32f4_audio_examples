/* audio_in_to_wav firmware: streams raw 16 kHz int16 PCM over UART at
 * 921600 baud, captured from the onboard MP45DT02 PDM microphone.
 *
 * Run tools/uart_to_wav.py on the host to receive and save a WAV file.
 *
 * Adapted from a known-working debug_main.cpp in an earlier internal project:
 *   - Converted from .cpp to plain C (the code was already C-compatible;
 *     this project has no C++/ExecuTorch dependency).
 *   - Renamed file to main.c; comments reworded for this standalone project.
 *   - Protocol, constants, and control flow are otherwise unchanged.
 *
 * This file is identical between the real-hardware build (linked against
 * pdm_mic.c, real I2S2/DMA capture) and the Renode build (linked against
 * synthetic_mic.c instead — see ../renode/). Both provide the same
 * pdm_mic_init()/pdm_mic_get_ring()/pdm_mic_samples_written() API declared
 * in pdm_mic.h, so main.c does not need to know which one it's talking to.
 *
 * Protocol:
 *   1. Board resets, inits hardware (UART temporarily at 115200).
 *   2. Switches UART to 921600 baud.
 *   3. Sends "START\r\n" -- host Python waits for this line.
 *   4. Streams raw little-endian int16 PCM samples indefinitely.
 *      Green LED toggles every chunk as a heartbeat.
 *
 * Windowing: this file wants a plain continuous stream (every sample sent
 * exactly once, in order), not overlapping analysis windows, so it picks
 * hop == window size below -- see pdm_mic.h's "Windowing model" comment for
 * the general caller pattern this is a degenerate (zero-overlap) case of.
 */

#include "hal.h"
#include "pdm_mic.h"
#include "stm32f407.h"
#include <stdint.h>

/* 921600 baud @ APB1=42 MHz:
 *   USARTDIV = 42000000 / (16 * 921600) = 2.848
 *   Mantissa=2, Fraction=round(0.848*16)=14 -> BRR=(2<<4)|14=0x2E
 *   Actual baud = 42000000 / (16 * 2.875) ~= 913043 (0.93% error) */
#define BRR_921600  0x2EU

/* Samples per UART transmit chunk. This doubles as both "window size" and
 * "hop size" in pdm_mic.h's windowing model -- making them equal is what
 * gives zero overlap (every sample transmitted exactly once). To instead
 * transmit overlapping windows (e.g. for a consumer that wants 1 second of
 * audio with a 20 ms overlap between windows), split this into separate
 * WINDOW_SAMPLES / HOP_SAMPLES constants with HOP_SAMPLES < WINDOW_SAMPLES,
 * and increase PCM_RING_SIZE in pdm_mic.c/synthetic_mic.c so it stays well
 * above WINDOW_SAMPLES -- the ring must hold a full window plus enough
 * margin (ring_capacity - HOP_SAMPLES) for this loop to finish consuming
 * one window before the next hop's data overwrites it. */
#define CHUNK_SAMPLES   8000U

int main(void) {
    hal_init();
    pdm_mic_init();

    /* Reconfigure USART2 to 921600 baud for binary streaming.
     * Disable USART before changing BRR (RM0090 Section 30.3.4). */
    USART2->CR1 &= ~USART_CR1_UE;
    USART2->BRR  = BRR_921600;
    USART2->CR1 |=  USART_CR1_UE;

    uart_puts("START\r\n");

    const int16_t *ring;
    uint32_t       ring_capacity;
    pdm_mic_get_ring(&ring, &ring_capacity);

    uint32_t next_emit  = CHUNK_SAMPLES;  /* first chunk ready once this many
                                            * samples have been captured */
    uint8_t  led_state  = 0;

    while (1) {
        uint32_t written = pdm_mic_samples_written();

        /* Drain every chunk that's come due, not just the newest one, so a
         * momentarily slow UART write can't silently drop audio -- see the
         * "Windowing model" comment in pdm_mic.h for why this anchors on
         * next_emit rather than re-slicing from the latest `written`. */
        while ((int32_t)(written - next_emit) >= 0) {
            uint32_t start = next_emit - CHUNK_SAMPLES;  /* == 0 overlap: the
                                                            * end of the
                                                            * previous chunk */
            uint32_t src   = start % ring_capacity;
            uint32_t avail = ring_capacity - src;

            if (CHUNK_SAMPLES <= avail) {
                uart_write_bytes(&ring[src], CHUNK_SAMPLES * sizeof(int16_t));
            } else {
                uart_write_bytes(&ring[src], avail * sizeof(int16_t));
                uart_write_bytes(&ring[0],   (CHUNK_SAMPLES - avail) * sizeof(int16_t));
            }

            next_emit += CHUNK_SAMPLES;

            led_state ^= 1;
            led_set(led_state);  /* toggle green LED as heartbeat */
        }
    }
}
