#!/usr/bin/env python3
"""Wrap the raw PCM captured by audio_out_demo.resc's SPI3->DR write hook
into a real .wav file, for listening to or diffing against the source WAV
that was streamed to the board.

The capture is stereo (audio_out.c writes each mono sample to both the left
and right channel slots, per src/audio_out.c's fill_dac_buf()), interleaved
L/R, 16-bit signed, 16 kHz -- matching the firmware's I2S3 configuration.

Usage:
    python3 renode/wav_capture_to_wav.py --output captured.wav
    python3 renode/wav_capture_to_wav.py --input /tmp/audio_out_capture.raw --output captured.wav
"""

import argparse
import wave

SAMPLE_RATE = 16000


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--input", default="/tmp/audio_out_capture.raw",
                   help="Raw capture file written by audio_out_demo.resc (default: /tmp/audio_out_capture.raw)")
    p.add_argument("--output", default="captured.wav", help="Output WAV file (default: captured.wav)")
    args = p.parse_args()

    with open(args.input, "rb") as f:
        raw = f.read()

    n_channel_samples = len(raw) // 2
    if n_channel_samples % 2 != 0:
        raw = raw[:-2]  # drop a trailing odd half-frame, if any

    with wave.open(args.output, "w") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(SAMPLE_RATE)
        wf.writeframes(raw)

    n_frames = len(raw) // 4
    print(f"Wrote {args.output}: {n_frames} stereo frames ({n_frames / SAMPLE_RATE:.2f}s)")
    print(f"Play with: aplay {args.output}  (macOS: afplay; WSL2: any Windows player)")


if __name__ == "__main__":
    main()
