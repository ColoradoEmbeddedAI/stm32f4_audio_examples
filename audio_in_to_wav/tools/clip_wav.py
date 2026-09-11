#!/usr/bin/env python3
"""Extract a sub-clip from a WAV file by start time and length.

Useful for pulling a single 1-second window out of a longer capture (e.g.
from uart_to_wav.py) to feed to a host-side inference binary that only ever
looks at the first second of whatever WAV it's given.

Preserves the input's sample rate/width/channel count exactly -- no
resampling or format conversion (see wav_to_pcm_bin.py for that).

Usage:
    python3 tools/clip_wav.py capture.wav --start 1.5 --length-ms 1000 --output clip.wav
"""

import argparse
import sys
import wave


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("input", help="Input WAV file")
    p.add_argument("--start", type=float, default=0.0,
                   help="Clip start time in seconds (default: 0.0)")
    p.add_argument("--length-ms", type=float, required=True,
                   help="Clip length in milliseconds")
    p.add_argument("--output", required=True, help="Output WAV file")
    args = p.parse_args()

    if args.start < 0:
        sys.exit("--start must be >= 0")
    if args.length_ms <= 0:
        sys.exit("--length-ms must be > 0")

    with wave.open(args.input, "rb") as wf:
        n_channels = wf.getnchannels()
        sampwidth = wf.getsampwidth()
        framerate = wf.getframerate()
        n_frames = wf.getnframes()

        start_frame = round(args.start * framerate)
        if start_frame >= n_frames:
            sys.exit(f"--start {args.start}s is past the end of the input "
                      f"({n_frames / framerate:.3f}s long)")

        length_frames = round(args.length_ms / 1000.0 * framerate)
        end_frame = min(start_frame + length_frames, n_frames)
        if end_frame - start_frame < length_frames:
            got_ms = (end_frame - start_frame) / framerate * 1000.0
            print(f"WARNING: requested {args.length_ms:.1f}ms but only "
                  f"{got_ms:.1f}ms available from --start {args.start}s "
                  f"-- clip will be shorter than requested", file=sys.stderr)

        wf.setpos(start_frame)
        frames = wf.readframes(end_frame - start_frame)

    with wave.open(args.output, "w") as out:
        out.setnchannels(n_channels)
        out.setsampwidth(sampwidth)
        out.setframerate(framerate)
        out.writeframes(frames)

    n_clipped = end_frame - start_frame
    print(f"Wrote {n_clipped} frames ({n_clipped / framerate * 1000.0:.1f}ms) "
          f"starting at {args.start}s to {args.output}")


if __name__ == "__main__":
    main()
