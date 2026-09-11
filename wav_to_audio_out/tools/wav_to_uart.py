#!/usr/bin/env python3
"""Stream a WAV file over UART to the wav_to_audio_out firmware for playback
through the STM32F4 Discovery board's CS43L22 codec (headphone/speaker out).

There is no known-working reference for this direction anywhere in this
repo, so this protocol is new design -- see ../src/uart_rx.h for the
firmware-side rationale. Summary:
  - Board boots at 115200 baud, switches to 921600, sends "START\\r\\n".
  - Host sends a 4-byte little-endian uint32 total-sample-count header.
  - Board sends a 1-byte ACK (0x06) each time its ring buffer frees up
    UART_RX_WINDOW_BYTES of space (it also grants a burst of initial
    credits right after "START\\r\\n" so the host doesn't wait a round trip
    before the first chunk). The host may only send one window's worth of
    PCM bytes per credit held -- this is the flow control that keeps the
    board's ring buffer from overflowing (UART can push data ~3x faster
    than 16 kHz/16-bit real-time playback consumes it).

Usage:
    python3 tools/wav_to_uart.py song.wav [--port /dev/ttyACM0]
    python3 tools/wav_to_uart.py song.wav --tcp localhost:3456

Any input WAV is converted to mono/16-bit/16 kHz PCM before sending (the
sample rate the firmware's I2S3 clock config is fixed to).
"""

import argparse
import audioop
import socket
import sys
import wave


BAUD_RATE     = 921600
SYNC_MARKER   = b"START\r\n"
SYNC_TIMEOUT  = 10        # seconds to wait for firmware boot
ACK_BYTE      = 0x06
WINDOW_BYTES  = 4096      # must match UART_RX_WINDOW_BYTES in ../src/uart_rx.h
TARGET_RATE   = 16000
TARGET_WIDTH  = 2
TARGET_CHANNELS = 1


class TcpSerialAdapter:
    """Thin wrapper over a TCP socket exposing the subset of pyserial's
    Serial API this script uses, so the same logic works against a Renode
    UART bridge created by `emulation CreateServerSocketTerminal`."""

    def __init__(self, host, port, timeout):
        self._sock = socket.create_connection((host, port), timeout=timeout)
        self._timeout = timeout
        self._sock.settimeout(timeout)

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

    def write(self, data):
        self._sock.sendall(data)

    def close(self):
        self._sock.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


def parse_args():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("wav_file", help="WAV file to play on the board")
    p.add_argument("--port", default=None, help="Serial port (default: /dev/ttyACM0)")
    p.add_argument("--tcp", default=None, metavar="HOST:PORT",
                   help="Connect to a Renode UART bridge over TCP instead of a serial port, "
                        "e.g. --tcp localhost:3456")
    return p.parse_args()


def open_transport(args):
    if args.tcp:
        host, _, port_s = args.tcp.partition(":")
        if not port_s:
            sys.exit("--tcp must be HOST:PORT, e.g. --tcp localhost:3456")
        print(f"Connecting to Renode UART bridge at {host}:{port_s} ...", flush=True)
        return TcpSerialAdapter(host, int(port_s), SYNC_TIMEOUT)

    port = args.port or "/dev/ttyACM0"
    try:
        import serial
    except ImportError:
        sys.exit("pyserial not found. Install with:  pip install pyserial")
    print(f"Opening {port} at {BAUD_RATE} baud ...", flush=True)
    try:
        return serial.Serial(port, BAUD_RATE, timeout=SYNC_TIMEOUT)
    except serial.SerialException as e:
        sys.exit(f"Could not open serial port: {e}")


def load_and_convert(path):
    with wave.open(path, "rb") as wf:
        n_channels = wf.getnchannels()
        sampwidth = wf.getsampwidth()
        framerate = wf.getframerate()
        raw = wf.readframes(wf.getnframes())

    try:
        if n_channels != TARGET_CHANNELS:
            raw = audioop.tomono(raw, sampwidth, 0.5, 0.5)
        if sampwidth != TARGET_WIDTH:
            raw = audioop.lin2lin(raw, sampwidth, TARGET_WIDTH)
            sampwidth = TARGET_WIDTH
        if framerate != TARGET_RATE:
            raw, _ = audioop.ratecv(raw, sampwidth, TARGET_CHANNELS, framerate, TARGET_RATE, None)
    except (ImportError, NameError):
        sys.exit(
            "The stdlib 'audioop' module is unavailable (removed in Python 3.13+).\n"
            "Pre-convert the file instead, then re-run with the converted file:\n"
            f"  ffmpeg -ar {TARGET_RATE} -ac 1 -sample_fmt s16 -i {path} converted.wav"
        )

    return raw


def wait_for_sync(ser):
    print(f"Waiting for firmware sync (timeout {SYNC_TIMEOUT}s) ...", flush=True)
    buf = b""
    ser.timeout = SYNC_TIMEOUT
    while True:
        chunk = ser.read(1)
        if not chunk:
            sys.exit("Timed out waiting for firmware START marker.\n"
                     "  - Is the board powered and flashed with this firmware?\n"
                     "  - Did you reset the board after starting this script?\n"
                     "  - Is the baud rate / TCP bridge correct?")
        buf += chunk
        if buf.endswith(SYNC_MARKER):
            print("Sync received -- firmware is ready.", flush=True)
            return
        if len(buf) > 256:
            buf = buf[-len(SYNC_MARKER):]


def send_header(ser, total_samples):
    ser.write(total_samples.to_bytes(4, byteorder="little"))


def stream_with_flow_control(ser, pcm_bytes):
    total_bytes = len(pcm_bytes)
    sent = 0
    credit = 0
    ser.timeout = 5

    print(f"Streaming {total_bytes} bytes ({total_bytes // 2} samples) ...", end="", flush=True)
    dot_interval = max(1, total_bytes // 20)
    next_dot = dot_interval

    while sent < total_bytes:
        while credit == 0:
            b = ser.read(1)
            if not b:
                sys.exit(f"\nTimed out waiting for an ACK credit after sending "
                         f"{sent}/{total_bytes} bytes -- is the board still running?")
            credit += b.count(bytes([ACK_BYTE]))

        chunk = pcm_bytes[sent:sent + WINDOW_BYTES]
        ser.write(chunk)
        sent += len(chunk)
        credit -= 1

        if sent >= next_dot:
            print(".", end="", flush=True)
            next_dot += dot_interval

    print(" done.", flush=True)


def main():
    args = parse_args()
    pcm_bytes = load_and_convert(args.wav_file)
    total_samples = len(pcm_bytes) // TARGET_WIDTH

    with open_transport(args) as ser:
        wait_for_sync(ser)
        send_header(ser, total_samples)
        stream_with_flow_control(ser, pcm_bytes)

    print(f"\nSent {total_samples} samples ({total_samples / TARGET_RATE:.1f}s of audio).")


if __name__ == "__main__":
    main()
