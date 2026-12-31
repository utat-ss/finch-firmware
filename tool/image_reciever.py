# Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
# SPDX-License-Identifier: Apache-2.0

# Receive one camera frame from the payload board (CSP over UART) and save it as raw YUYV.
#
# Usage:
#   python image_reciever.py [--uart /dev/ttyUSB0] [--baud 115200] [--output output.yuv]

import argparse

import serial

OWN_ADDR = 1
IMAGE_PORT = 10
FRAME_SIZE = 320 * 240 * 2  # QVGA, 2 bytes per pixel

# KISS framing, see libcsp's csp_if_kiss.c: FEND, TNC_DATA, escaped(CSP header + data + CRC32), FEND
FEND = b"\xc0"
CSP_HEADER_SIZE = 6
CRC_SIZE = 4
CSP_FLAG_CRC32 = 0x01


def make_crc_table() -> list[int]:
    table = []
    for crc in range(256):
        for _ in range(8):
            crc = (crc >> 1) ^ (0x82F63B78 if crc & 1 else 0)
        table.append(crc)
    return table


CRC_TABLE = make_crc_table()


def crc32c(data: bytes) -> int:
    crc = 0xFFFFFFFF
    for byte in data:
        crc = CRC_TABLE[(crc ^ byte) & 0xFF] ^ (crc >> 8)
    return crc ^ 0xFFFFFFFF


def decode_packet(raw: bytes) -> tuple[int, int, bytes] | None:
    """Decode the bytes between two FENDs into (destination, port, data), or None if invalid."""
    packet = raw[1:].replace(b"\xdb\xdc", b"\xc0").replace(b"\xdb\xdd", b"\xdb")
    if len(packet) < CSP_HEADER_SIZE + CRC_SIZE:
        return None

    packet, crc = packet[:-CRC_SIZE], int.from_bytes(packet[-CRC_SIZE:], "big")
    # Like libcsp, accept a CRC computed either with or without the CSP header
    if crc not in (crc32c(packet), crc32c(packet[CSP_HEADER_SIZE:])):
        return None

    # CSP 2 header: priority(2) destination(14) source(14) dest port(6) source port(6) flags(6)
    header = int.from_bytes(packet[:CSP_HEADER_SIZE], "big")
    data = packet[CSP_HEADER_SIZE:]
    if header & CSP_FLAG_CRC32:  # Second CRC, separate from the KISS one
        data = data[:-CRC_SIZE]
    return (header >> 32) & 0x3FFF, (header >> 12) & 0x3F, data


def receive_frame(port: serial.Serial) -> bytes:
    frame = b""
    buf = b""
    while len(frame) < FRAME_SIZE:
        *chunks, buf = (buf + port.read(port.in_waiting or 1)).split(FEND)
        for chunk in chunks:
            if not chunk:
                continue  # Nothing between the end of one packet and the start of the next
            packet = decode_packet(chunk)
            if packet is None:
                print(f"\nIgnored {len(chunk)} bytes that are not a valid packet")
                continue
            dst, dport, data = packet
            if dst == OWN_ADDR and dport == IMAGE_PORT:
                frame += data
                print(f"\rReceived {len(frame)}/{FRAME_SIZE} bytes", end="", flush=True)
    print()
    return frame[:FRAME_SIZE]


def main():
    parser = argparse.ArgumentParser(description="Receive a camera frame from the payload board over UART")
    parser.add_argument("--uart", metavar="DEVICE", default="/dev/ttyUSB0", help="serial device (default: %(default)s)")
    parser.add_argument("--baud", type=int, default=115200, help="UART baud rate (default: %(default)s)")
    parser.add_argument("--output", default="output.yuv", help="output file (default: %(default)s)")
    args = parser.parse_args()

    with serial.Serial(args.uart, args.baud) as port:
        print(f"Waiting for a frame on {args.uart}, press Ctrl+C to exit")
        frame = receive_frame(port)

    with open(args.output, "wb") as f:
        f.write(frame)
    print(f"Frame complete, saved to {args.output}")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print()
