#!/usr/bin/env python3
"""Install a ringtone on a Qingping CGD1 alarm clock and test it.

The tool talks to the clock with the Bluetooth adapter of this computer, the ESP32 is not involved. It needs the
token of the clock: the one configured as `token` of the qingping_clock component.

    pip3 install -r tools/requirements.txt
    export QINGPING_TOKEN=00112233445566778899aabbccddeeff
    python3 tools/ringtone.py install --address 58:2D:34:00:00:00
    python3 tools/ringtone.py install --address 58:2D:34:00:00:00 --file my.mp3 --ringtone "Custom 1"
    python3 tools/ringtone.py test --address 58:2D:34:00:00:00

The protocol is described in docs/PROTOCOL.md.
"""

from __future__ import annotations

import argparse
import asyncio
from collections.abc import AsyncIterator
from contextlib import asynccontextmanager
from dataclasses import dataclass
from datetime import UTC, datetime, timedelta
import gzip
import http.client
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import urllib.error
import urllib.request

RINGS_URL = "https://qingplus.cleargrass.com/raw/rings"
# Most downloads take less than 2 s, a stalled connection rarely recovers: rather give up early and retry
HTTP_TIMEOUT = 5
HTTP_ATTEMPTS = 12

CHAR_COMMAND = "00000001-0000-1000-8000-00805f9b34fb"
CHAR_ACK = "00000002-0000-1000-8000-00805f9b34fb"
CHAR_DATA_WRITE = "0000000b-0000-1000-8000-00805f9b34fb"
CHAR_DATA_NOTIFY = "0000000c-0000-1000-8000-00805f9b34fb"

CMD_SET_CONFIG = 0x01
CMD_AUTH_CONFIRM = 0x02
CMD_AUDIO_BLOCK = 0x08
CMD_AUDIO_INIT = 0x10

STATUS_OK = 0x00
# Answer to the audio init only: the clock started the upload although the link is not in its fast mode
STATUS_BUSY = 0x09
STATUS_TEXT = {
    0x01: "wrong token",
    0x04: "saving failed",
    0x07: "flash write error or transfer inactive",
    0x08: "no token stored, pair the clock first",
    0x09: "busy",
}

CONFIG_SIZE = 20
CONFIG_FLAGS = 5
CONFIG_UTC_OFFSET = 6  # In steps of 6 minutes
CONFIG_UTC_OFFSET_POSITIVE = 13
CONFIG_RINGTONE = 16

PACKET_SIZE = 128
BLOCK_SIZE = 4 * PACKET_SIZE
MAX_AUDIO_SIZE = 96 * 1024
SAMPLE_RATE = 8000

SCAN_TIMEOUT = 30
ACK_TIMEOUT = 10
CLEANUP_ATTEMPTS = 3

CMD_SET_ALARM = 0x05
SLOTS = 16
ENTRY_SIZE = 5
EMPTY = b"\xff" * ENTRY_SIZE
FLAG_ALARMS_OFF = 0x10


class ClockError(Exception):
    """An error with a message for the user."""


@dataclass(frozen=True)
class Ringtone:
    signature: bytes
    name: str
    url: str = ""


# The signatures of the ringtones of the apps and the two which clOwOck uses for own files
KNOWN_SIGNATURES = [
    Ringtone(bytes.fromhex("fdc366a5"), "Beep"),
    Ringtone(bytes.fromhex("ea2d4c02"), "Cuckoo"),
    Ringtone(bytes.fromhex("0961bb77"), "Digital Ringtone"),
    Ringtone(bytes.fromhex("ba2c2c8c"), "Digital Ringtone 2"),
    Ringtone(bytes.fromhex("1d019fd6"), "Exotic Guitar"),
    Ringtone(bytes.fromhex("26522519"), "Forest Piano"),
    Ringtone(bytes.fromhex("6e70b659"), "Lively Piano"),
    Ringtone(bytes.fromhex("8f004886"), "Story Piano"),
    Ringtone(bytes.fromhex("791bacb3"), "Telephone Ringtone"),
    Ringtone(bytes.fromhex("deaddead"), "Custom 1"),
    Ringtone(bytes.fromhex("beefbeef"), "Custom 2"),
]


def parse_rings(document: bytes) -> list[Ringtone]:
    """Parse the ringtone list of the server: {"<signature>": {"name": ..., "wav": ..., "pcm": ...}}."""
    try:
        rings = [
            Ringtone(bytes.fromhex(signature), ring["name"], ring["pcm"])
            for signature, ring in json.loads(document).items()
        ]
    except (ValueError, KeyError, TypeError, AttributeError) as err:
        raise ClockError(f"Unexpected ringtone list: {err!r}") from err
    if not rings or any(len(ring.signature) != 4 for ring in rings):
        raise ClockError("Unexpected ringtone list")
    if any(not ring.url.startswith("https://") for ring in rings):
        raise ClockError("The ringtone list contains a link which is not https")
    return sorted(rings, key=lambda ring: ring.name)


def pad_audio(audio: bytes) -> bytes:
    """Pad to full blocks with an end marker (0x00) and 0xFF: the clock acknowledges full blocks only."""
    if not audio:
        raise ClockError("The ringtone is empty")
    audio += b"\x00"
    audio += b"\xff" * (-len(audio) % BLOCK_SIZE)
    if len(audio) > MAX_AUDIO_SIZE:
        raise ClockError(
            f"The ringtone is too long ({len(audio)} bytes, at most {MAX_AUDIO_SIZE})"
        )
    return audio


def convert_audio(path: Path) -> bytes:
    """Convert an audio file to the format of the clock with ffmpeg: unsigned 8 bit PCM, 8000 Hz, mono."""
    if not path.is_file():
        raise ClockError(f"File not found: {path}")
    print(f"Converting {path.name}")
    command = [
        "ffmpeg",
        "-v",
        "error",
        "-nostdin",
        "-i",
        str(path.resolve()),
        "-map",
        "0:a:0",
    ]
    command += [
        "-t",
        str(MAX_AUDIO_SIZE / SAMPLE_RATE + 1),
        "-ac",
        "1",
        "-ar",
        str(SAMPLE_RATE),
        "-f",
        "u8",
        "-",
    ]
    try:
        result = subprocess.run(command, capture_output=True, check=False)
    except FileNotFoundError as err:
        raise ClockError(
            "ffmpeg is required to convert audio files, please install it"
        ) from err
    if result.returncode != 0:
        raise ClockError(f"ffmpeg: {result.stderr.decode(errors='replace').strip()}")
    audio = result.stdout
    if len(audio) >= MAX_AUDIO_SIZE:
        # One byte is left for the end marker
        print(f"  Cut to the maximum of {MAX_AUDIO_SIZE / SAMPLE_RATE:.1f} s")
        audio = audio[: MAX_AUDIO_SIZE - 1]
    # 0x00 marks the end of the audio, a clipped sample must not stop the playback
    return audio.replace(b"\x00", b"\x01")


def audio_init_frame(size: int, signature: bytes) -> bytes:
    return bytes((0x08, CMD_AUDIO_INIT)) + size.to_bytes(3, "little") + signature


def parse_token(value: str) -> bytes:
    try:
        token = bytes.fromhex(value)
    except ValueError:
        token = b""
    if len(token) != 16:
        raise ClockError("The token must be 32 hex characters")
    return token


def is_config(frame: bytes) -> bool:
    return len(frame) == CONFIG_SIZE and frame[:2] == b"\x13\x02"


def select_ringtone_frame(config: bytes, signature: bytes) -> bytes:
    """Build the settings write which selects the ringtone and keeps all other settings."""
    return bytes((config[0], CMD_SET_CONFIG)) + config[2:CONFIG_RINGTONE] + signature


def find_ringtone(rings: list[Ringtone], value: str) -> Ringtone | None:
    """Find a ringtone by its number in the menu, its name or its signature."""
    value = value.strip().lower()
    for number, ring in enumerate(rings, 1):
        if value in (str(number), ring.name.lower(), ring.signature.hex()):
            return ring
    return None


def http_get(url: str) -> bytes:
    """Download a file. The server is slow at times and drops connections, so this is retried."""
    for attempt in range(1, HTTP_ATTEMPTS + 1):
        try:
            with urllib.request.urlopen(url, timeout=HTTP_TIMEOUT) as response:
                data = response.read()
                # The server compresses the list even if the client does not ask for it
                return (
                    gzip.decompress(data)
                    if response.headers.get("Content-Encoding") == "gzip"
                    else data
                )
        except urllib.error.HTTPError as err:
            raise ClockError(f"{url}: {err}") from err
        except (OSError, EOFError, http.client.HTTPException) as err:
            if attempt == HTTP_ATTEMPTS:
                raise ClockError(f"{url}: {err}") from err
            print(f"  Download failed ({err}), retrying")
            time.sleep(1)
    raise AssertionError("unreachable")


class Clock:
    """A connected clock."""

    def __init__(self, client) -> None:
        self._client = client
        self._frames: asyncio.Queue[bytes] = asyncio.Queue()

    async def start(self, token: bytes) -> None:
        for char in (CHAR_ACK, CHAR_DATA_NOTIFY):
            await self._client.start_notify(
                char, lambda _, data: self._frames.put_nowait(bytes(data))
            )
        await self.write(CHAR_COMMAND, bytes((0x11, CMD_AUTH_CONFIRM)) + token)
        self.check(await self.ack(CMD_AUTH_CONFIRM), "Authentication")

    async def read_config(self) -> bytes:
        await self.write(CHAR_DATA_WRITE, b"\x01\x02")
        return await self.wait_for(is_config, "the settings")

    async def upload(self, audio: bytes, signature: bytes) -> None:
        # The packets need an MTU of 133, BlueZ negotiates 141. It is not checked here because bleak keeps reporting the
        # minimum if the services were resolved before the negotiation. A failed transfer shows up as a missing
        # acknowledgement.
        audio = pad_audio(audio)
        await self.write(CHAR_DATA_WRITE, audio_init_frame(len(audio), signature))
        status = await self.ack(CMD_AUDIO_INIT)
        if status != STATUS_BUSY:
            self.check(status, "Starting the upload")

        for block in range(0, len(audio), BLOCK_SIZE):
            for offset in range(block, block + BLOCK_SIZE, PACKET_SIZE):
                packet = (
                    bytes((0x81, CMD_AUDIO_BLOCK))
                    + audio[offset : offset + PACKET_SIZE]
                )
                await self._client.write_gatt_char(
                    CHAR_DATA_WRITE, packet, response=True
                )
            self.check(await self.ack(CMD_AUDIO_BLOCK), f"Upload at byte {block}")
            print(
                f"\r  {(block + BLOCK_SIZE) * 100 // len(audio):3d} %",
                end="",
                flush=True,
            )
        print()

    async def select(self, signature: bytes) -> None:
        """Select the uploaded ringtone, the clock rejects the signature if its audio is not stored."""
        config = await self.read_config()
        if config[CONFIG_RINGTONE:] != signature:
            await self.write(CHAR_DATA_WRITE, select_ringtone_frame(config, signature))
            self.check(await self.ack(CMD_SET_CONFIG), "Selecting the ringtone")
            config = await self.read_config()
        if config[CONFIG_RINGTONE:] != signature:
            raise ClockError(
                f"The clock did not take over the ringtone, it reports {config[CONFIG_RINGTONE:].hex()}"
            )

    async def write(self, char: str, frame: bytes) -> None:
        # Leftovers of an earlier request must not be taken for the answer to this one
        while not self._frames.empty():
            self._frames.get_nowait()
        await self._client.write_gatt_char(char, frame, response=True)

    async def wait_for(self, matches, what: str) -> bytes:
        try:
            async with asyncio.timeout(ACK_TIMEOUT):
                while not matches(frame := await self._frames.get()):
                    pass
        except TimeoutError as err:
            raise ClockError(f"The clock did not answer ({what})") from err
        return frame

    async def ack(self, command: int) -> int:
        """Wait for the acknowledgement 04 ff <command> 00 <status>."""
        prefix = bytes((0x04, 0xFF, command, 0x00))
        frame = await self.wait_for(
            lambda data: len(data) == 5 and data[:4] == prefix,
            f"acknowledgement 0x{command:02x}",
        )
        return frame[4]

    @staticmethod
    def check(status: int, action: str) -> None:
        if status != STATUS_OK:
            raise ClockError(
                f"{action} failed: {STATUS_TEXT.get(status, f'status 0x{status:02x}')}"
            )


def ringtone_name(signature: bytes) -> str:
    ring = find_ringtone(KNOWN_SIGNATURES, signature.hex())
    return ring.name if ring else f"unknown ({signature.hex()})"


@asynccontextmanager
async def connect(address: str, token: bytes) -> AsyncIterator[Clock]:
    """Connect to the clock and authenticate."""
    from bleak import BleakClient, BleakScanner
    from bleak.exc import BleakError

    done = False
    failure: ClockError | None = None
    try:
        print(f"Searching for {address}")
        # macOS hides the MAC addresses unless use_bdaddr is set, the other systems ignore it
        device = await BleakScanner.find_device_by_address(
            address, timeout=SCAN_TIMEOUT, cb={"use_bdaddr": True}
        )
        if device is None:
            raise ClockError(
                "Clock not found. Is it in range and not connected to an app or the ESP32?"
            )
        async with BleakClient(device) as client:
            clock = Clock(client)
            try:
                await clock.start(token)
                yield clock
            except ClockError as err:
                failure = err
                raise
            done = True
    except (BleakError, TimeoutError) as err:
        raise ClockError(f"Bluetooth error: {err!r}") from err
    except EOFError as err:
        # Some versions of bleak and dbus-fast raise this while disconnecting, everything is done by then
        if failure is not None:
            raise failure from None
        if not done:
            raise ClockError(
                "The connection to the Bluetooth service was lost"
            ) from err


async def install(ring: Ringtone, audio: bytes, args: argparse.Namespace) -> None:
    async with connect(args.address, args.token) as clock:
        current = (await clock.read_config())[CONFIG_RINGTONE:]
        print(f"Current ringtone: {ringtone_name(current)}")
        # Always uploaded: after an interrupted upload the clock still reports the previous ringtone
        print(f"Uploading {ring.name}")
        await clock.upload(audio, ring.signature)
        await clock.select(ring.signature)
        print(f"Installed: {ring.name}")


def choose(rings: list[Ringtone]) -> Ringtone:
    for number, ring in enumerate(rings, 1):
        print(f"{number:3d}) {ring.name}")
    while True:
        ring = find_ringtone(rings, input(f"Ringtone (1-{len(rings)}): "))
        if ring is not None:
            return ring
        print("Unknown ringtone")


def ring_time(now: datetime, config: bytes) -> datetime:
    """The next full minute which is at least one minute away, in the time shown by the clock."""
    offset = timedelta(minutes=config[CONFIG_UTC_OFFSET] * 6)
    if not config[CONFIG_UTC_OFFSET_POSITIVE]:
        offset = -offset
    return (now + offset + timedelta(minutes=2)).replace(second=0, microsecond=0)


def is_empty(entry: bytes) -> bool:
    return entry[1] == 0xFF or entry[2] == 0xFF


async def read_alarms(clock: Clock) -> list[bytes]:
    """Read all slots, the clock sends them in packets of 3: 11 06 <first slot> <entries>."""
    alarms: dict[int, bytes] = {}
    await clock.write(CHAR_DATA_WRITE, b"\x01\x06")
    while len(alarms) < SLOTS:
        frame = await clock.wait_for(
            lambda data: len(data) >= 8 and data[:2] == b"\x11\x06", "the alarms"
        )
        for index in range((len(frame) - 3) // ENTRY_SIZE):
            if frame[2] + index < SLOTS:
                start = 3 + index * ENTRY_SIZE
                alarms[frame[2] + index] = frame[start : start + ENTRY_SIZE]
    return [alarms[slot] for slot in range(SLOTS)]


async def write_alarm(clock: Clock, slot: int, entry: bytes) -> None:
    await clock.write(CHAR_DATA_WRITE, bytes((0x07, CMD_SET_ALARM, slot)) + entry)
    clock.check(await clock.ack(CMD_SET_ALARM), "Writing the alarm")
    stored = (await read_alarms(clock))[slot]
    if stored != entry:
        raise ClockError("The clock did not take over the alarm")


async def find_slot(clock: Clock) -> int:
    """Find an empty slot, other alarms are never overwritten."""
    for slot, entry in enumerate(await read_alarms(clock)):
        if is_empty(entry):
            return slot
    raise ClockError("All alarm slots of the clock are in use")


async def delete_alarm(clock: Clock, slot: int, entry: bytes) -> None:
    """Delete the alarm of the test, unless the slot was changed in the meantime."""
    # The clock turns the alarm off (first byte) once it rang
    if (await read_alarms(clock))[slot][1:] == entry[1:]:
        await write_alarm(clock, slot, EMPTY)


def cmd_list(args: argparse.Namespace) -> None:
    for ring in parse_rings(http_get(RINGS_URL)):
        print(f"{ring.name} ({ring.signature.hex()})")


def cmd_install(args: argparse.Namespace) -> None:
    if args.file:
        audio = convert_audio(args.file)
        rings = KNOWN_SIGNATURES
    else:
        audio = None
        rings = parse_rings(http_get(RINGS_URL))
    if args.file and not args.ringtone:
        print(
            "The clock stores no name of its own, select the known ringtone to store the file as:"
        )
    ring = find_ringtone(rings, args.ringtone) if args.ringtone else choose(rings)
    if ring is None:
        raise ClockError(
            f"Unknown ringtone: {args.ringtone}. Select one of: {', '.join(ring.name for ring in rings)}"
        )
    if audio is None:
        print(f"Downloading {ring.name}")
        audio = http_get(ring.url)
    else:
        ring = Ringtone(ring.signature, f"{args.file.name} as {ring.name}")
    print(f"  {len(audio)} bytes, {len(audio) / SAMPLE_RATE:.1f} s")
    asyncio.run(install(ring, audio, args))


async def start_test(args: argparse.Namespace, alarms: list[tuple[int, bytes]]) -> None:
    """Set an alarm which rings once and add it to alarms before it is written."""
    async with connect(args.address, args.token) as clock:
        config = await clock.read_config()
        print(f"Current ringtone: {ringtone_name(config[CONFIG_RINGTONE:])}")
        if config[CONFIG_FLAGS] & FLAG_ALARMS_OFF:
            raise ClockError(
                "All alarms of the clock are turned off, it would not ring"
            )
        slot = await find_slot(clock)
        ring = ring_time(datetime.now(UTC), config)
        entry = bytes((1, ring.hour, ring.minute, 0, 0))
        alarms.append((slot, entry))
        await write_alarm(clock, slot, entry)
        print(f"The clock rings at {ring:%H:%M}")


async def stop_test(args: argparse.Namespace, slot: int, entry: bytes) -> None:
    for attempt in range(1, CLEANUP_ATTEMPTS + 1):
        try:
            async with connect(args.address, args.token) as clock:
                await delete_alarm(clock, slot, entry)
                print("Alarm deleted")
            return
        except ClockError as err:
            if attempt == CLEANUP_ATTEMPTS:
                raise ClockError(
                    f"{err}. The alarm at {entry[1]:02d}:{entry[2]:02d} (slot {slot}) may still be set, delete it yourself"
                ) from err
            print(f"Deleting the alarm failed ({err}), retrying")


def cmd_test(args: argparse.Namespace) -> None:
    alarms: list[tuple[int, bytes]] = []
    try:
        asyncio.run(start_test(args, alarms))
        input(
            "Stop it with the button of the clock, then press Enter to delete the alarm "
        )
    finally:
        # On errors and Ctrl+C as well
        print()
        for alarm in alarms:
            asyncio.run(stop_test(args, *alarm))


def parse_args() -> argparse.Namespace:
    clock = argparse.ArgumentParser(add_help=False)
    clock.add_argument(
        "-a", "--address", required=True, help="MAC address of the clock"
    )
    clock.add_argument(
        "-t",
        "--token",
        default=os.environ.get("QINGPING_TOKEN", ""),
        help="token of the clock, 32 hex characters (default: $QINGPING_TOKEN)",
    )

    parser = argparse.ArgumentParser(
        description="Install a ringtone on a Qingping CGD1 alarm clock and test it."
    )
    commands = parser.add_subparsers(required=True, metavar="{list,install,test}")
    command = commands.add_parser("list", help="list the ringtones of the apps")
    command.set_defaults(func=cmd_list)
    command = commands.add_parser(
        "install",
        parents=[clock],
        help="install a ringtone, it replaces the one stored in the clock",
    )
    command.add_argument(
        "-r",
        "--ringtone",
        help="one of the known ringtones (default: select from a menu): "
        + ", ".join(ring.name for ring in KNOWN_SIGNATURES[:-2]),
    )
    command.add_argument(
        "-i",
        "--file",
        type=Path,
        help="install this audio file instead (at most 12.3 s, requires ffmpeg). The clock stores it as the selected "
        "ringtone, additionally to the ones above: "
        + ", ".join(ring.name for ring in KNOWN_SIGNATURES[-2:]),
    )
    command.set_defaults(func=cmd_install)
    command = commands.add_parser(
        "test",
        parents=[clock],
        help="let the clock ring once within two minutes and delete the alarm afterwards",
    )
    command.set_defaults(func=cmd_test)
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    try:
        if hasattr(args, "token"):
            # Checked first, so a mistake shows up before the download
            args.token = parse_token(args.token)
        args.func(args)
    except ClockError as err:
        print(f"Error: {err}", file=sys.stderr)
        return 1
    except ImportError as err:
        print(
            f"Error: {err}. Install it with: pip3 install -r tools/requirements.txt",
            file=sys.stderr,
        )
        return 1
    except (KeyboardInterrupt, EOFError):
        print("\nAborted", file=sys.stderr)
        return 130
    return 0


if __name__ == "__main__":
    sys.exit(main())
