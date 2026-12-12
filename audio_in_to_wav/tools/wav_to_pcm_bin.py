#!/usr/bin/env python3
"""Convert a reference WAV file into a raw little-endian int16 PCM binary,
for injecting into a running Renode simulation (see ../renode/audio_in_demo.resc
and ../src/synthetic_mic.c).

Conversion logic (mono/16-bit/16 kHz) is identical to wav_to_c_array.py, which
embeds a WAV at *build* time. This script instead produces a raw .bin that
../renode/audio_in_demo.resc pokes directly into an already-compiled
firmware.elf's synthetic_audio_pcm buffer via `sysbus LoadBinary`, so a single
build can replay any reference WAV (up to the buffer's compiled-in capacity)
selected at Renode invocation time, with no rebuild.

Usage:
    python3 tools/wav_to_pcm_bin.py input.wav --output /tmp/injected.bin \\
        --max-samples 96000

--max-samples must match (or be smaller than) SYNTHETIC_AUDIO_PCM_LEN in
the build's generated/synthetic_audio_data.h -- the firmware.elf currently in use
cannot be made to accept more samples than it was built with.
"""

import argparse
import struct
import sys
import warnings
import wave

TARGET_RATE = 16000
TARGET_WIDTH = 2  # bytes (16-bit)
TARGET_CHANNELS = 1


def import_audioop():
    """Only needed when the input isn't already mono/16-bit/16 kHz.
    audioop is deprecated in Python 3.12 (warning silenced here) and was
    removed in 3.13."""
    with warnings.catch_warnings():
        warnings.simplefilter("ignore", DeprecationWarning)
        try:
            import audioop
        except ImportError:
            sys.exit("This WAV needs format conversion, but the stdlib 'audioop' module is\n"
                     "unavailable (removed in Python 3.13+). Pre-convert it instead:\n"
                     f"  ffmpeg -i in.wav -ar {TARGET_RATE} -ac 1 -sample_fmt s16 converted.wav")
    return audioop


def load_and_convert(path, max_samples):
    with wave.open(path, "rb") as wf:
        n_channels = wf.getnchannels()
        sampwidth = wf.getsampwidth()
        framerate = wf.getframerate()
        raw = wf.readframes(wf.getnframes())

    if (n_channels, sampwidth, framerate) != (TARGET_CHANNELS, TARGET_WIDTH, TARGET_RATE):
        audioop = import_audioop()
    if n_channels != TARGET_CHANNELS:
        raw = audioop.tomono(raw, sampwidth, 0.5, 0.5)
    if sampwidth != TARGET_WIDTH:
        raw = audioop.lin2lin(raw, sampwidth, TARGET_WIDTH)
        sampwidth = TARGET_WIDTH
    if framerate != TARGET_RATE:
        raw, _ = audioop.ratecv(raw, sampwidth, TARGET_CHANNELS, framerate, TARGET_RATE, None)

    if max_samples is not None:
        raw = raw[: max_samples * TARGET_WIDTH]

    n_samples = len(raw) // TARGET_WIDTH
    samples = list(struct.unpack(f"<{n_samples}h", raw[: n_samples * 2]))
    return samples


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("input", help="Reference WAV file to convert")
    p.add_argument("--output", required=True, help="Output raw PCM .bin path")
    p.add_argument("--max-samples", type=int, default=None,
                    help="Truncate to this many samples (must not exceed the "
                         "target firmware's compiled-in buffer capacity)")
    args = p.parse_args()

    samples = load_and_convert(args.input, args.max_samples)
    if not samples:
        sys.exit("No samples produced -- check the input WAV file.")

    with open(args.output, "wb") as f:
        f.write(struct.pack(f"<{len(samples)}h", *samples))

    print(f"Wrote {len(samples)} samples ({len(samples) * 2} bytes) to {args.output}")


if __name__ == "__main__":
    main()
