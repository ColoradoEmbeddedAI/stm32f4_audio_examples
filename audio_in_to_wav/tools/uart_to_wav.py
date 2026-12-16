#!/usr/bin/env python3
"""Capture raw PCM audio streamed from the audio_in_to_wav firmware and save as WAV.

Adapted from a known-working capture script from an earlier internal
project, with --tcp host:port added as an alternative to --port, so the
identical script can drive a real serial port OR a Renode UART bridge
created by `emulation CreateServerSocketTerminal <port> ...` in a .resc
script (see ../renode/audio_in_demo.resc).

Usage:
    python3 tools/uart_to_wav.py --port /dev/ttyUSB0 --duration 10 --output out.wav    # Linux/WSL
    python3 tools/uart_to_wav.py --port /dev/cu.usbserial-0001 --duration 10 --output out.wav  # macOS
    python3 tools/uart_to_wav.py --tcp localhost:3456 --duration 10 --output out.wav    # Renode

The firmware must be built and flashed (real hardware) or running under
Renode (see ../renode/audio_in_demo.resc) before running this script.

Steps:
    1. Flash the firmware (or start it under Renode).
    2. Run this script, then press the board's black reset button (it waits
       up to 10 s for the firmware's START marker, which is sent only once,
       right after boot).
    3. The script captures for --duration seconds, then saves the WAV.
    4. Listen with:  aplay out.wav (Linux), afplay out.wav (macOS), or
       open it in Audacity

Sanity check on peak amplitude:
    < 10        -> mic not producing signal (check PB10/PC3 wiring, PDM_GAIN_NUM/PDM_GAIN_SHIFT)
    200-5000    -> normal speech, mic is working
    > 30000     -> clipping (lower PDM_GAIN_NUM or raise PDM_GAIN_SHIFT in src/pdm_mic.c)
"""

import argparse
import platform
import socket
import struct
import sys
import time
import wave


SAMPLE_RATE  = 16000
BAUD_RATE    = 921600
SYNC_MARKER  = b"START\r\n"
SYNC_TIMEOUT = 10  # seconds to wait for firmware boot


class TcpSerialAdapter:
    """Thin wrapper over a TCP socket exposing the subset of pyserial's
    Serial API this script uses, so the same capture logic works against a
    Renode `CreateServerSocketTerminal` bridge."""

    def __init__(self, host, port, timeout):
        self._sock = socket.create_connection((host, port), timeout=timeout)
        self.timeout = timeout

    @property
    def timeout(self):
        return self._timeout

    @timeout.setter
    def timeout(self, value):
        self._timeout = value
        self._sock.settimeout(value)

    def read(self, n=1):
        try:
            data = self._sock.recv(n)
        except socket.timeout:
            return b""
        return data if data else b""

    def reset_input_buffer(self):
        self._sock.setblocking(False)
        try:
            while self._sock.recv(4096):
                pass
        except (BlockingIOError, socket.timeout):
            pass
        finally:
            self._sock.setblocking(True)
            self._sock.settimeout(self._timeout)

    def close(self):
        self._sock.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


def parse_args():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--port", default=None,
                   help="Serial port: /dev/ttyUSB0 on Linux/WSL, /dev/cu.usbserial-* on "
                        "macOS (list them with: python3 -m serial.tools.list_ports -v). "
                        "Default if neither --port nor --tcp given: /dev/ttyUSB0")
    p.add_argument("--tcp", default=None, metavar="HOST:PORT",
                   help="Connect to a Renode UART bridge over TCP instead of a serial port, "
                        "e.g. --tcp localhost:3456")
    p.add_argument("--duration", type=float, default=30.0,
                   help="Recording duration in seconds (default: 30)")
    p.add_argument("--output",   default="captured_audio.wav",
                   help="Output WAV file (default: captured_audio.wav)")
    return p.parse_args()


def open_transport(args):
    if args.tcp:
        host, _, port_s = args.tcp.partition(":")
        if not port_s:
            sys.exit("--tcp must be HOST:PORT, e.g. --tcp localhost:3456")
        print(f"Connecting to Renode UART bridge at {host}:{port_s} ...", flush=True)
        return TcpSerialAdapter(host, int(port_s), SYNC_TIMEOUT)

    port = args.port or "/dev/ttyUSB0"
    try:
        import serial
    except ImportError:
        sys.exit("pyserial not found. Activate the venv that has it (setup part 1D),\n"
                 "e.g.  source ~/executorch/et-env/bin/activate  or  source ~/venvs/serial/bin/activate")
    print(f"Opening {port} at {BAUD_RATE} baud ...", flush=True)
    try:
        return serial.Serial(port, BAUD_RATE, timeout=SYNC_TIMEOUT)
    except serial.SerialException as e:
        sys.exit(f"Could not open serial port: {e}")


def wait_for_sync(ser, reset_hint):
    """Read until we see the START\\r\\n sync marker from the firmware.
    SYNC_TIMEOUT is an overall deadline: if the board is already streaming
    (no reset), bytes keep arriving but the marker never does."""
    hint = " -- press the board's reset button now" if reset_hint else ""
    print(f"Waiting for firmware sync (timeout {SYNC_TIMEOUT}s){hint} ...", flush=True)
    buf = b""
    ser.timeout = 0.5
    deadline = time.monotonic() + SYNC_TIMEOUT
    while True:
        if time.monotonic() >= deadline:
            sys.exit("Timed out waiting for firmware START marker.\n"
                     "  - Is the board powered and flashed with this firmware?\n"
                     "  - Did you reset the board after starting this script?\n"
                     "  - Is the baud rate / TCP bridge correct?")
        chunk = ser.read(1)
        if not chunk:
            continue
        buf += chunk
        if buf.endswith(SYNC_MARKER):
            print("Sync received -- firmware is streaming.", flush=True)
            return
        # Keep buffer bounded to avoid unbounded growth on junk bytes
        if len(buf) > 256:
            buf = buf[-len(SYNC_MARKER):]


def capture(ser, n_samples):
    """Read exactly n_samples int16 samples (2*n_samples bytes) from ser."""
    n_bytes = n_samples * 2
    data = bytearray()
    # The firmware sends nothing at all until pdm_mic.c's mic-settling warmup
    # period elapses (WARMUP_HALVES * 10ms -- currently ~3s), so the first
    # read needs a longer timeout than steady-state streaming does. Once
    # streaming has actually started, drop to a tight timeout so a real stall
    # is still caught quickly.
    ser.timeout = 6

    print(f"Recording {n_samples} samples ({n_bytes} bytes) ...", end="", flush=True)
    dot_interval = max(1, n_bytes // 20)  # print a dot every 5%
    next_dot = dot_interval

    while len(data) < n_bytes:
        remaining = n_bytes - len(data)
        chunk = ser.read(min(remaining, 4096))
        if not chunk:
            sys.exit(f"\nSerial read timed out after receiving {len(data)} / {n_bytes} bytes.")
        if len(data) == 0:
            ser.timeout = 2
        data.extend(chunk)
        if len(data) >= next_dot:
            print(".", end="", flush=True)
            next_dot += dot_interval

    print(" done.", flush=True)
    return bytes(data)


def save_wav(path, raw_bytes, sample_rate):
    with wave.open(path, "w") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)      # int16 = 2 bytes
        wf.setframerate(sample_rate)
        wf.writeframes(raw_bytes)


def print_stats(raw_bytes):
    n = len(raw_bytes) // 2
    samples = struct.unpack(f"<{n}h", raw_bytes)
    peak = max(abs(s) for s in samples)
    rms  = (sum(s * s for s in samples) / n) ** 0.5
    print(f"  Samples : {n}")
    print(f"  Peak    : {peak}")
    print(f"  RMS     : {rms:.1f}")
    if peak < 10:
        print("  WARNING : peak < 10 -- mic may not be working "
              "(check PB10/PC3 wiring or PDM_GAIN_NUM/PDM_GAIN_SHIFT)")
    elif peak > 30000:
        print("  WARNING : clipping detected -- lower PDM_GAIN_NUM or raise PDM_GAIN_SHIFT in src/pdm_mic.c")
    else:
        print("  Status  : amplitude looks reasonable")


def main():
    args = parse_args()
    n_samples = int(args.duration * SAMPLE_RATE)

    with open_transport(args) as ser:
        ser.reset_input_buffer()
        wait_for_sync(ser, reset_hint=not args.tcp)
        raw = capture(ser, n_samples)

    save_wav(args.output, raw, SAMPLE_RATE)
    print(f"\nSaved to {args.output}")
    print_stats(raw)
    player = "afplay" if sys.platform == "darwin" else "aplay"
    print(f"\nPlay with:  {player} {args.output}")
    if "microsoft" in platform.release().lower():
        print("  (WSL2: or open it with a Windows player, e.g. 'explorer.exe .' and double-click it)")


if __name__ == "__main__":
    main()
