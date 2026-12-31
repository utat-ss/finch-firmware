# Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
# SPDX-License-Identifier: Apache-2.0

# Send CSP packets to a FINCH board over SocketCAN or UART using csp_py (pip install cubesat-space-protocol-py).
# UART also needs pyserial (pip install pyserial).
#
# Usage:
#   python csptool.py [--channel can0] [--node 1]
#   python csptool.py --uart /dev/ttyUSB0 [--baud 115200] [--node 1]
# then pick a command from the menu.

import argparse
import asyncio
import enum
import struct

import can
import csp_py
from csp_py.crc32 import calculate_crc32
from csp_py.interfaces.can import CspCanInterface
from csp_py.interfaces.serializing_interface import CspSerializingInterface

OBC_ADDR = 1
OWN_ADDR = 3
ADCS_SERVICE_PORT = 10

# The ADCS definitions below mirror include/finch/adcs_service/adcs_service.h and must be kept in sync with it.
ADCS_ID_SIZE = 12


class AdcsServiceCmdType(enum.IntEnum):
    GET_ID = 0x01


class AdcsServiceStatus(enum.IntEnum):
    OK = 0x00
    ERR_UNKNOWN_CMD = 0x01
    ERR_ADCS = 0x02


ADCS_SERVICE_CMD = struct.Struct("<B")  # type
ADCS_SERVICE_RES = struct.Struct(f"<BB{ADCS_ID_SIZE}s")  # status, cmd_type, data

# Important: The CRC32 send flag is needed becuause of an issue in libcsp where the check for CRC is hard coded in csp_bind_callback (See https://github.com/libcsp/libcsp/issues/972)
# The issue should be resolved in a few days so the CRC flag should be removed when that happens.
SEND_FLAGS = csp_py.CspPacketFlags.CRC32


async def handle_incoming_frames(iface: CspCanInterface, bus: can.BusABC):
    reader = can.AsyncBufferedReader()
    can.Notifier(bus, [reader], loop=asyncio.get_running_loop())
    while True:
        msg = await reader.get_message()
        if msg.is_extended_id and not msg.is_error_frame:
            await iface.on_can_frame(msg.arbitration_id, bytes(msg.data))


# KISS framing, compatible with libcsp's csp_if_kiss.c:
#   FEND, TNC_DATA, escaped(CSP header + data + CRC32), FEND
# The CRC32 here is always present and is separate from the one enabled by the CSP CRC32 flag.
KISS_FEND = b"\xc0"
KISS_FESC = b"\xdb"
KISS_ESC_FEND = b"\xdb\xdc"
KISS_ESC_FESC = b"\xdb\xdd"
KISS_TNC_DATA = b"\x00"
CSP_HEADER_SIZE = 6
CRC32_SIZE = 4


def kiss_encode(frame: bytes) -> bytes:
    frame += struct.pack("!I", calculate_crc32(frame[CSP_HEADER_SIZE:]))
    escaped = frame.replace(KISS_FESC, KISS_ESC_FESC).replace(KISS_FEND, KISS_ESC_FEND)
    return KISS_FEND + KISS_TNC_DATA + escaped + KISS_FEND


def kiss_decode(raw: bytes) -> bytes | None:
    """Decode the bytes between two FENDs. Returns None if they are not a valid frame."""
    frame = raw[1:].replace(KISS_ESC_FEND, KISS_FEND).replace(KISS_ESC_FESC, KISS_FESC)
    if len(frame) < CSP_HEADER_SIZE + CRC32_SIZE:
        return None
    frame, (crc,) = frame[:-CRC32_SIZE], struct.unpack("!I", frame[-CRC32_SIZE:])
    # Like libcsp, accept a CRC computed either with or without the CSP header
    if crc not in (calculate_crc32(frame), calculate_crc32(frame[CSP_HEADER_SIZE:])):
        return None
    return frame


async def handle_incoming_uart(iface: CspSerializingInterface, reader: asyncio.StreamReader):
    buf = b""
    try:
        while data := await reader.read(4096):
            *chunks, buf = (buf + data).split(KISS_FEND)
            for chunk in chunks:
                frame = kiss_decode(chunk)
                if frame is not None:
                    await iface.on_incoming_frame(frame)
        print("UART closed")
    except OSError as e:
        print(f"UART read failed: {e}")


async def cmd_ping(node: csp_py.CspNode, dst: int):
    size = 100
    print(f"Pinging node {dst} with {size} bytes...")
    rtt = await csp_py.ping(node, dst=dst, size=size, send_flags=SEND_FLAGS)
    print(f"Reply from node {dst}: bytes={size} time={rtt * 1000:.1f} ms")


async def cmd_adcs_get_id(node: csp_py.CspNode, dst: int):
    print(f"Requesting ADCS ID from node {dst}...")
    sock = await node.connect(dst=dst, port=ADCS_SERVICE_PORT, send_flags=SEND_FLAGS)
    await sock.send(data=bytearray(ADCS_SERVICE_CMD.pack(AdcsServiceCmdType.GET_ID)))
    response = await sock.recv()
    if len(response.data) != ADCS_SERVICE_RES.size:
        print(f"Reply from node {dst}: unexpected size {len(response.data)} (expected {ADCS_SERVICE_RES.size})")
        return
    status, cmd_type, data = ADCS_SERVICE_RES.unpack(bytes(response.data))
    if status != AdcsServiceStatus.OK:
        try:
            status_name = AdcsServiceStatus(status).name
        except ValueError:
            status_name = "UNKNOWN"
        print(f"Reply from node {dst}: error status=0x{status:02x} ({status_name})")
        return
    print(f"Reply from node {dst}: cmd=0x{cmd_type:02x} id={data.hex(' ')}")


COMMANDS = [
    ("ping", cmd_ping),
    ("adcs get id", cmd_adcs_get_id),
]

REPLY_TIMEOUT_S = 5


async def menu(node: csp_py.CspNode, dst: int):
    while True:
        print()
        for i, (name, _) in enumerate(COMMANDS, start=1):
            print(f"  {i}) {name}")
        print("  q) exit")

        # Read input on a thread so the router and rx tasks keep running
        choice = (await asyncio.to_thread(input, "> ")).strip().lower()
        if choice in ("q", "quit", "exit"):
            return
        if not choice.isdigit() or not 1 <= int(choice) <= len(COMMANDS):
            print("Invalid choice")
            continue

        _, cmd = COMMANDS[int(choice) - 1]
        try:
            await asyncio.wait_for(cmd(node, dst), timeout=REPLY_TIMEOUT_S)
        except asyncio.TimeoutError:
            print(f"No reply within {REPLY_TIMEOUT_S}s")


def open_can(channel: str):
    iface = CspCanInterface()
    bus = can.Bus(interface="socketcan", channel=channel, bitrate=100000)

    async def send_can_frame(can_id: int, data: bytes):
        bus.send(can.Message(arbitration_id=can_id, data=data, is_extended_id=True))

    iface.send_can_frame = send_can_frame
    return iface, handle_incoming_frames(iface, bus), bus.shutdown


async def open_uart(device: str, baud: int):
    import serial  # Only needed for UART

    port = serial.Serial(device, baudrate=baud)
    reader = asyncio.StreamReader()
    transport, _ = await asyncio.get_running_loop().connect_read_pipe(
        lambda: asyncio.StreamReaderProtocol(reader), port
    )

    async def send_frame(frame: bytes):
        port.write(kiss_encode(frame))

    iface = CspSerializingInterface(send_frame)
    return iface, handle_incoming_uart(iface, reader), transport.close


async def main(args: argparse.Namespace):
    node = csp_py.CspNode()
    if args.uart:
        iface, rx_handler, close = await open_uart(args.uart, args.baud)
    else:
        iface, rx_handler, close = open_can(args.channel)
    node.router.add_interface(iface, address=OWN_ADDR, netmask_bits=10) # Add the interface to CSP node

    router = asyncio.create_task(node.router.arun()) # Set up CSP Router thread
    rx = asyncio.create_task(rx_handler) # Callback for incoming frames

    try:
        await menu(node, args.node)
    finally:
        rx.cancel()
        router.cancel()
        close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Send CSP commands to a FINCH board over CAN or UART")
    link = parser.add_mutually_exclusive_group()
    link.add_argument("--channel", default="can0", help="SocketCAN channel (default: can0)")
    link.add_argument("--uart", metavar="DEVICE", help="use CSP over UART (KISS) on this serial device instead of CAN")
    parser.add_argument("--baud", type=int, default=115200, help="UART baud rate (default: 115200)")
    parser.add_argument("--node", type=int, default=OBC_ADDR, help=f"CSP address to talk to (default: {OBC_ADDR}, the OBC)")
    args = parser.parse_args()

    try:
        asyncio.run(main(args))
    except (KeyboardInterrupt, EOFError):
        pass
