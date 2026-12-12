#!/usr/bin/env python3
"""One-command wrapper: convert a reference WAV and launch the Renode
audio_in_to_wav demo replaying it -- no firmware rebuild required.

Runs entirely against the already-built build/stm32-renode/firmware.elf
(see ../CMakeLists.txt's MIC_SOURCE=synthetic preset). This script:
  1. Reads that ELF's synthetic_audio_pcm buffer capacity (its compiled-in
     maximum, 96000 samples / 6 seconds by default -- see
     SYNTHETIC_AUDIO_SECONDS in ../CMakeLists.txt).
  2. Converts --wav to mono/16-bit/16 kHz PCM via wav_to_pcm_bin.py,
     truncated to that capacity.
  3. Launches Renode with renode/audio_in_demo.resc, overriding $pcm_file/
     $pcm_samples so the injected audio replaces the compiled-in default
     for this run only.

Usage:
    python3 tools/run_audio_in_demo.py --wav ../testdata/sample_1s.wav

Then, in another terminal, same as running audio_in_demo.resc by hand:
    python3 tools/uart_to_wav.py --tcp localhost:3456 --duration 3 --output out.wav
"""

import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_WAV = PROJECT_ROOT / ".." / "testdata" / "sample.wav"
FIRMWARE_ELF = PROJECT_ROOT / "build" / "stm32-renode" / "firmware.elf"
DEMO_RESC = PROJECT_ROOT / "renode" / "audio_in_demo.resc"


def find_renode():
    renode = shutil.which("renode")
    if renode:
        return renode
    sys.exit("renode not found on PATH -- install it or add it to PATH first.")


def get_pcm_capacity(elf_path):
    """Read synthetic_audio_pcm's compiled-in size (bytes) from the ELF
    symbol table, so this script always matches whatever capacity the
    current build was compiled with -- no hardcoded assumption."""
    readelf = shutil.which("arm-none-eabi-readelf")
    if not readelf:
        sys.exit("arm-none-eabi-readelf not found on PATH.")
    out = subprocess.check_output([readelf, "-s", str(elf_path)], text=True)
    for line in out.splitlines():
        if "synthetic_audio_pcm" in line and "synthetic_audio_pcm_len" not in line:
            fields = line.split()
            size_bytes = int(fields[2], 16)
            return size_bytes // 2
    sys.exit("Could not find synthetic_audio_pcm symbol in firmware.elf -- "
              "was it built with the stm32-renode preset?")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--wav", default=str(DEFAULT_WAV),
                    help="Reference WAV to replay (default: ../testdata/sample.wav)")
    p.add_argument("--elf", default=str(FIRMWARE_ELF),
                    help="firmware.elf to run (default: build/stm32-renode/firmware.elf)")
    args = p.parse_args()

    elf_path = Path(args.elf)
    if not elf_path.exists():
        sys.exit(f"{elf_path} not found -- build it first:\n"
                  f"  cmake --preset stm32-renode && cmake --build --preset stm32-renode")

    renode = find_renode()
    max_samples = get_pcm_capacity(elf_path)

    with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as tmp:
        pcm_path = Path(tmp.name)

    convert_script = Path(__file__).resolve().parent / "wav_to_pcm_bin.py"
    subprocess.check_call([
        sys.executable, str(convert_script), args.wav,
        "--output", str(pcm_path),
        "--max-samples", str(max_samples),
    ])
    n_samples = pcm_path.stat().st_size // 2
    if n_samples < max_samples:
        print(f"Note: {args.wav} has only {n_samples} samples "
              f"(buffer capacity is {max_samples}) -- it will loop.")

    print(f"Launching Renode with {args.wav} ({n_samples} samples)...")
    cmd = [
        renode, "--disable-xwt",
        "-e", f"$bin = @{elf_path}",
        "-e", f"$pcm_file = @{pcm_path}",
        "-e", f"$pcm_samples = {n_samples}",
        "-e", f"s @{DEMO_RESC}",
    ]
    try:
        subprocess.run(cmd, cwd=str(PROJECT_ROOT))
    finally:
        pcm_path.unlink(missing_ok=True)


if __name__ == "__main__":
    main()
