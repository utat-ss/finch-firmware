# Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
# SPDX-License-Identifier: Apache-2.0

# Send CSP packets to the OBC over SocketCAN using csp_py (pip install cubesat-space-protocol-py).
#
# Usage:
#   python csptool.py [--channel can0]
# then pick a command from the menu.

import argparse
import asyncio
import enum
import struct
import typing
from pathlib import Path

import can
import csp_py
from csp_py.interfaces.can import CspCanInterface

OBC_ADDR = 1
OWN_ADDR = 3
CSP_REBOOT_PORT = 4
ADCS_SERVICE_PORT = 10
DFU_SERVICE_PORT = 11

CSP_REBOOT_MAGIC = 0x80078007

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

# The DFU definitions below mirror include/finch/dfu_service/dfu_service.h and must be kept in sync with it.
DFU_CHUNK_SIZE = 128


class DfuServiceCmdType(enum.IntEnum):
    STATUS = 0x01
    BEGIN = 0x02
    WRITE = 0x03
    FINISH = 0x04
    CONFIRM = 0x05


class DfuServiceStatus(enum.IntEnum):
    OK = 0x00
    ERR_UNKNOWN_CMD = 0x01
    ERR_PACKET = 0x02
    ERR_STATE = 0x03
    ERR_SIZE = 0x04
    ERR_OFFSET = 0x05
    ERR_FLASH = 0x06
    ERR_IMAGE = 0x07


DFU_SERVICE_CMD = struct.Struct("<B")  # type
DFU_SERVICE_BEGIN = struct.Struct("<BI")  # type, image_size
DFU_SERVICE_WRITE = struct.Struct("<BI")  # type, offset (followed by data)
DFU_SERVICE_FINISH = struct.Struct("<BB")  # type, permanent
# status, cmd_type, swap_type, confirmed, image_size, bytes_written, ver_major, ver_minor, ver_revision, ver_build_num
DFU_SERVICE_RES = struct.Struct("<BBBBIIBBHI")


class DfuServiceRes(typing.NamedTuple):
    status: int
    cmd_type: int
    swap_type: int
    confirmed: int
    image_size: int
    bytes_written: int
    ver_major: int
    ver_minor: int
    ver_revision: int
    ver_build_num: int


# BOOT_SWAP_TYPE_* from zephyr/dfu/mcuboot.h
BOOT_SWAP_TYPES = {1: "none", 2: "test", 3: "permanent", 4: "revert", 5: "fail"}
MCUBOOT_IMAGE_MAGIC = 0x96F3B83D
DFU_DEFAULT_IMAGE = "build/obc/zephyr/zephyr.signed.bin"
DFU_WRITE_RETRIES = 3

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


async def cmd_ping(node: csp_py.CspNode):
    size = 100
    print(f"Pinging node {OBC_ADDR} with {size} bytes...")
    rtt = await csp_py.ping(node, dst=OBC_ADDR, size=size, send_flags=SEND_FLAGS)
    print(f"Reply from node {OBC_ADDR}: bytes={size} time={rtt * 1000:.1f} ms")


async def cmd_adcs_get_id(node: csp_py.CspNode):
    print(f"Requesting ADCS ID from node {OBC_ADDR}...")
    sock = await node.connect(dst=OBC_ADDR, port=ADCS_SERVICE_PORT, send_flags=SEND_FLAGS)
    await sock.send(data=bytearray(ADCS_SERVICE_CMD.pack(AdcsServiceCmdType.GET_ID)))
    response = await sock.recv()
    if len(response.data) != ADCS_SERVICE_RES.size:
        print(f"Reply from node {OBC_ADDR}: unexpected size {len(response.data)} (expected {ADCS_SERVICE_RES.size})")
        return
    status, cmd_type, data = ADCS_SERVICE_RES.unpack(bytes(response.data))
    if status != AdcsServiceStatus.OK:
        try:
            status_name = AdcsServiceStatus(status).name
        except ValueError:
            status_name = "UNKNOWN"
        print(f"Reply from node {OBC_ADDR}: error status=0x{status:02x} ({status_name})")
        return
    print(f"Reply from node {OBC_ADDR}: cmd=0x{cmd_type:02x} id={data.hex(' ')}")


def dfu_status_name(status: int) -> str:
    try:
        return DfuServiceStatus(status).name
    except ValueError:
        return f"UNKNOWN(0x{status:02x})"


async def dfu_request(node: csp_py.CspNode, payload: bytes) -> DfuServiceRes:
    sock = await node.connect(dst=OBC_ADDR, port=DFU_SERVICE_PORT, send_flags=SEND_FLAGS)
    try:
        await sock.send(data=bytearray(payload))
        response = await asyncio.wait_for(sock.recv(), timeout=REPLY_TIMEOUT_S)
    finally:
        sock.close()
    if len(response.data) != DFU_SERVICE_RES.size:
        raise RuntimeError(f"unexpected DFU reply size {len(response.data)} (expected {DFU_SERVICE_RES.size})")
    return DfuServiceRes(*DFU_SERVICE_RES.unpack(bytes(response.data)))


def print_dfu_status(res: DfuServiceRes):
    confirmed = "confirmed" if res.confirmed else "NOT confirmed"
    print(f"Running image: {res.ver_major}.{res.ver_minor}.{res.ver_revision}+{res.ver_build_num} ({confirmed})")
    print(f"Next boot swap: {BOOT_SWAP_TYPES.get(res.swap_type, f'unknown ({res.swap_type})')}")
    print(f"Upload: {res.bytes_written}/{res.image_size} bytes")


async def cmd_dfu_status(node: csp_py.CspNode):
    res = await dfu_request(node, DFU_SERVICE_CMD.pack(DfuServiceCmdType.STATUS))
    print_dfu_status(res)


async def cmd_dfu_upload(node: csp_py.CspNode):
    path = (await asyncio.to_thread(input, f"Signed image [{DFU_DEFAULT_IMAGE}]: ")).strip() or DFU_DEFAULT_IMAGE
    permanent = (await asyncio.to_thread(input, "Make permanent (no revert)? [y/N]: ")).strip().lower() == "y"

    image = Path(path).read_bytes()
    if len(image) < 4 or struct.unpack_from("<I", image)[0] != MCUBOOT_IMAGE_MAGIC:
        print(f"{path} is not an MCUboot image, upload zephyr.signed.bin")
        return

    res = await dfu_request(node, DFU_SERVICE_BEGIN.pack(DfuServiceCmdType.BEGIN, len(image)))
    if res.status != DfuServiceStatus.OK:
        print(f"BEGIN failed: {dfu_status_name(res.status)}")
        return

    offset = 0
    while offset < len(image):
        chunk = image[offset:offset + DFU_CHUNK_SIZE]
        payload = DFU_SERVICE_WRITE.pack(DfuServiceCmdType.WRITE, offset) + chunk
        for _ in range(DFU_WRITE_RETRIES):
            try:
                res = await dfu_request(node, payload)
                break
            except asyncio.TimeoutError:
                print(f"\nNo reply for offset {offset}, retrying")
        else:
            print(f"\nUpload failed at offset {offset}")
            return

        if res.status == DfuServiceStatus.OK:
            offset += len(chunk)
        elif res.status == DfuServiceStatus.ERR_OFFSET and 0 <= res.bytes_written <= len(image):
            # A reply was lost after the OBC wrote the chunk; continue from where it is.
            offset = res.bytes_written
        else:
            print(f"\nWRITE failed at offset {offset}: {dfu_status_name(res.status)}")
            return
        print(f"\rUploaded {offset}/{len(image)} bytes ({100 * offset // len(image)}%)", end="", flush=True)
    print()

    res = await dfu_request(node, DFU_SERVICE_FINISH.pack(DfuServiceCmdType.FINISH, int(permanent)))
    if res.status != DfuServiceStatus.OK:
        print(f"FINISH failed: {dfu_status_name(res.status)}")
        return
    print_dfu_status(res)
    print("Upload complete. Reboot the OBC to swap in the new image.")


async def cmd_dfu_confirm(node: csp_py.CspNode):
    res = await dfu_request(node, DFU_SERVICE_CMD.pack(DfuServiceCmdType.CONFIRM))
    if res.status != DfuServiceStatus.OK:
        print(f"CONFIRM failed: {dfu_status_name(res.status)}")
        return
    print_dfu_status(res)


async def cmd_reboot(node: csp_py.CspNode):
    sock = await node.connect(dst=OBC_ADDR, port=CSP_REBOOT_PORT, send_flags=SEND_FLAGS)
    await sock.send(data=bytearray(struct.pack(">I", CSP_REBOOT_MAGIC)))
    sock.close()
    print(f"Reboot requested for node {OBC_ADDR} (no reply is sent)")


REPLY_TIMEOUT_S = 5

# (name, handler, overall timeout in seconds or None for no limit)
COMMANDS = [
    ("ping", cmd_ping, REPLY_TIMEOUT_S),
    ("adcs get id", cmd_adcs_get_id, REPLY_TIMEOUT_S),
    ("dfu status", cmd_dfu_status, REPLY_TIMEOUT_S),
    ("dfu upload", cmd_dfu_upload, None),
    ("dfu confirm", cmd_dfu_confirm, REPLY_TIMEOUT_S),
    ("reboot", cmd_reboot, REPLY_TIMEOUT_S),
]


async def menu(node: csp_py.CspNode):
    while True:
        print()
        for i, (name, _, _) in enumerate(COMMANDS, start=1):
            print(f"  {i}) {name}")
        print("  q) exit")

        # Read input on a thread so the router and CAN rx tasks keep running
        choice = (await asyncio.to_thread(input, "> ")).strip().lower()
        if choice in ("q", "quit", "exit"):
            return
        if not choice.isdigit() or not 1 <= int(choice) <= len(COMMANDS):
            print("Invalid choice")
            continue

        _, cmd, timeout = COMMANDS[int(choice) - 1]
        try:
            await asyncio.wait_for(cmd(node), timeout=timeout)
        except asyncio.TimeoutError:
            print(f"No reply within {REPLY_TIMEOUT_S}s")
        except (OSError, RuntimeError) as e:
            print(f"Error: {e}")


async def main(channel: str):
    node = csp_py.CspNode()
    iface = CspCanInterface()
    bus = can.Bus(interface="socketcan", channel=channel, bitrate=100000)

    async def send_can_frame(can_id: int, data: bytes):
        bus.send(can.Message(arbitration_id=can_id, data=data, is_extended_id=True))

    iface.send_can_frame = send_can_frame
    node.router.add_interface(iface, address=OWN_ADDR, netmask_bits=10) # Add CAN interface to CSP node

    router = asyncio.create_task(node.router.arun()) # Set up CSP Router thread
    rx = asyncio.create_task(handle_incoming_frames(iface, bus)) # Callback for incoming frames

    try:
        await menu(node)
    finally:
        rx.cancel()
        router.cancel()
        bus.shutdown()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Send CSP commands to the OBC over CAN")
    parser.add_argument("--channel", default="can0", help="SocketCAN channel (default: can0)")
    args = parser.parse_args()

    try:
        asyncio.run(main(args.channel))
    except (KeyboardInterrupt, EOFError):
        pass
