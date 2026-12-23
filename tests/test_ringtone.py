"""Tests for tools/ringtone.py, without network and Bluetooth."""

import asyncio
from datetime import UTC, datetime
import math
from pathlib import Path
import shutil
import struct
import sys
import wave

import pytest

sys.path.insert(0, str(Path(__file__).parent.parent / "tools"))

import ringtone as tool  # noqa: E402

RINGS = b"""{
  "6e70b659": {"name": "Lively Piano", "wav": "https://x/6e.wav", "pcm": "https://x/6e.pcm"},
  "fdc366a5": {"name": "Beep", "wav": "https://x/fd.wav", "pcm": "https://x/fd.pcm"}
}"""
BEEP = bytes.fromhex("fdc366a5")
PIANO = bytes.fromhex("6e70b659")
CONFIG = bytes.fromhex("130203005802100a0a1600070001 00ff".replace(" ", "")) + PIANO
TOKEN = bytes(range(16))


class FakeClient:
    """A clock which stores the audio like the real one."""

    def __init__(self, init_status=0, block_status=0):
        self.config = CONFIG
        self.audio = b""
        self.stored = PIANO
        self.init_status = init_status
        self.block_status = block_status
        self.callback = None

    async def start_notify(self, char, callback):
        self.callback = callback

    def ack(self, command, status=0):
        self.callback(None, bytearray((0x04, 0xFF, command, 0x00, status)))

    async def write_gatt_char(self, char, data, response):
        assert response
        if char == tool.CHAR_COMMAND:
            self.ack(0x02, 0 if data == b"\x11\x02" + TOKEN else 1)
        elif data == b"\x01\x02":
            self.callback(None, bytearray(self.config))
        elif data[:2] == b"\x08\x10":
            self.size = int.from_bytes(data[2:5], "little")
            self.stored = data[5:]
            self.ack(0x10, self.init_status)
        elif data[:2] == b"\x81\x08":
            assert len(data) == 130
            self.audio += data[2:]
            if len(self.audio) % 512 == 0:
                self.ack(0x08, self.block_status)
        elif data[:2] == b"\x13\x01":
            if data[16:] == self.stored:
                self.config = b"\x13\x02" + data[2:]
            self.ack(0x01)


def install(client, audio, token=TOKEN):
    async def run():
        clock = tool.Clock(client)
        await clock.start(token)
        await clock.upload(audio, BEEP)
        await clock.select(BEEP)

    asyncio.run(run())


def test_parse_rings():
    rings = tool.parse_rings(RINGS)
    assert [ring.name for ring in rings] == ["Beep", "Lively Piano"]
    assert rings[0] == tool.Ringtone(BEEP, "Beep", "https://x/fd.pcm")


@pytest.mark.parametrize(
    "document",
    [
        b"",
        b"[]",
        b"{}",
        b'{"zz": {}}',
        b'{"fd": {"name": "a", "pcm": "https://x"}}',
        RINGS.replace(b"https", b"file"),
    ],
)
def test_parse_rings_invalid(document):
    with pytest.raises(tool.ClockError):
        tool.parse_rings(document)


@pytest.mark.parametrize("value", ["1", "beep", " Beep ", "FDC366A5"])
def test_find_ringtone(value):
    assert tool.find_ringtone(tool.parse_rings(RINGS), value).signature == BEEP


@pytest.mark.parametrize("value", ["0", "3", "", "bee"])
def test_find_ringtone_unknown(value):
    assert tool.find_ringtone(tool.parse_rings(RINGS), value) is None


@pytest.mark.parametrize(
    ("size", "padding"),
    [(511, 1), (512, 512), (513, 511), (tool.MAX_AUDIO_SIZE - 1, 1)],
)
def test_pad_audio(size, padding):
    assert tool.pad_audio(b"\x80" * size) == b"\x80" * size + b"\x00" + b"\xff" * (
        padding - 1
    )


@pytest.mark.parametrize("size", [0, tool.MAX_AUDIO_SIZE])
def test_pad_audio_fails(size):
    with pytest.raises(tool.ClockError):
        tool.pad_audio(b"\x80" * size)


def test_audio_init_frame():
    assert tool.audio_init_frame(0x15800, BEEP) == bytes.fromhex("0810005801fdc366a5")


@pytest.mark.parametrize("value", ["", "zz", "00" * 15])
def test_parse_token_invalid(value):
    with pytest.raises(tool.ClockError):
        tool.parse_token(value)


@pytest.mark.parametrize("init_status", [0x00, 0x09])
def test_install(init_status):
    client = FakeClient(init_status=init_status)
    install(client, b"\x80" * 1000)
    assert client.size == 1024
    assert client.audio == tool.pad_audio(b"\x80" * 1000)
    assert client.config == CONFIG[:16] + BEEP


@pytest.mark.parametrize(
    ("options", "token", "message"),
    [
        ({}, bytes(16), "wrong token"),
        ({"init_status": 0x07}, TOKEN, "Starting the upload"),
        ({"block_status": 0x09}, TOKEN, "Upload at byte 0"),
    ],
)
def test_install_fails(options, token, message):
    client = FakeClient(**options)
    with pytest.raises(tool.ClockError, match=message):
        install(client, b"\x80" * 1000, token)
    assert client.config == CONFIG


def test_known_signatures():
    assert len({ring.signature for ring in tool.KNOWN_SIGNATURES}) == 11
    assert tool.ringtone_name(PIANO) == "Lively Piano"
    assert tool.ringtone_name(bytes(4)) == "unknown (00000000)"


def write_wav(path, seconds):
    with wave.open(str(path), "wb") as file:
        file.setparams((2, 2, 44100, 0, "NONE", ""))
        samples = (round(32767 * math.sin(i / 10)) for i in range(int(seconds * 44100)))
        file.writeframes(
            b"".join(struct.pack("<hh", sample, sample) for sample in samples)
        )


@pytest.mark.skipif(shutil.which("ffmpeg") is None, reason="requires ffmpeg")
@pytest.mark.parametrize(
    ("seconds", "size"), [(1, 8000), (14, tool.MAX_AUDIO_SIZE - 1)]
)
def test_convert_audio(tmp_path, seconds, size):
    write_wav(tmp_path / "in.wav", seconds)
    audio = tool.convert_audio(tmp_path / "in.wav")
    assert abs(len(audio) - size) <= 8
    assert 0 not in audio
    assert max(audio) > 200


@pytest.mark.skipif(shutil.which("ffmpeg") is None, reason="requires ffmpeg")
def test_convert_audio_invalid(tmp_path):
    (tmp_path / "in.mp3").write_text("no audio", encoding="utf-8")
    with pytest.raises(tool.ClockError, match="ffmpeg"):
        tool.convert_audio(tmp_path / "in.mp3")
    with pytest.raises(tool.ClockError, match="not found"):
        tool.convert_audio(tmp_path / "missing.mp3")


@pytest.fixture
def installed(monkeypatch):
    """Replace everything which needs ffmpeg, the network or Bluetooth, returns the installed ringtones."""
    calls = []

    async def install(ring, audio, args):
        calls.append((ring.signature, audio, args.token))

    monkeypatch.setattr(tool, "install", install)
    monkeypatch.setattr(tool, "convert_audio", lambda path: b"own")
    monkeypatch.setattr(
        tool, "http_get", lambda url: RINGS if url == tool.RINGS_URL else b"server"
    )
    monkeypatch.setattr("builtins.input", lambda prompt: "Custom 2")
    monkeypatch.setenv("QINGPING_TOKEN", TOKEN.hex())
    return calls


def cli(monkeypatch, *arguments):
    monkeypatch.setattr(sys, "argv", ["ringtone.py", *arguments])
    return tool.main()


@pytest.mark.parametrize(
    ("options", "expected"),
    [
        (["-i", "my.mp3", "-r", "custom 1"], (b"\xde\xad\xde\xad", b"own", TOKEN)),
        (["-i", "my.mp3", "-r", "lively piano"], (PIANO, b"own", TOKEN)),
        (["-i", "my.mp3"], (b"\xbe\xef\xbe\xef", b"own", TOKEN)),
        (["-r", "beep", "-t", "00" * 16], (BEEP, b"server", bytes(16))),
    ],
)
def test_install_command(monkeypatch, installed, options, expected):
    assert cli(monkeypatch, "install", "-a", "x", *options) == 0
    assert installed == [expected]


@pytest.mark.parametrize(
    ("options", "message"),
    [
        (
            ["-r", "custom 3"],
            "Unknown ringtone: custom 3. Select one of: Beep, Lively Piano",
        ),
        (["-r", "beep", "-t", "abc"], "32 hex characters"),
    ],
)
def test_install_command_fails(monkeypatch, installed, capsys, options, message):
    assert cli(monkeypatch, "install", "-a", "x", *options) == 1
    assert message in capsys.readouterr().err
    assert not installed


def test_list_needs_no_clock(monkeypatch, installed, capsys):
    monkeypatch.delenv("QINGPING_TOKEN")
    assert cli(monkeypatch, "list") == 0
    assert "Beep (fdc366a5)" in capsys.readouterr().out


@pytest.mark.parametrize("arguments", [[], ["install"], ["test"], ["unknown"]])
def test_invalid_arguments(monkeypatch, arguments):
    with pytest.raises(SystemExit):
        cli(monkeypatch, *arguments)


SUNDAY = bytes.fromhex("0014094000")


class FakeAlarmClient:
    def __init__(self, *alarms, flags=0, ignore_writes=False):
        self.alarms = list(alarms) + [tool.EMPTY] * (16 - len(alarms))
        self.flags = flags
        self.ignore_writes = ignore_writes
        self.callback = None

    async def start_notify(self, char, callback):
        self.callback = callback

    async def write_gatt_char(self, char, data, response):
        def notify(frame):
            self.callback(None, bytearray(frame))

        if data[:2] == b"\x11\x02":
            notify(b"\x04\xff\x02\x00\x00")
        elif data == b"\x01\x06":
            padded = self.alarms + [tool.EMPTY] * 2
            for first in range(0, 16, 3):
                notify(bytes((0x11, 0x06, first)) + b"".join(padded[first : first + 3]))
        elif data == b"\x01\x02":
            notify(b"\x13\x02\x05\x58\x02" + bytes((self.flags,)) + bytes(14))
        elif data[:2] == b"\x07\x05":
            if not self.ignore_writes:
                self.alarms[data[2]] = data[3:]
            notify(b"\x04\xff\x05\x00\x00")


def call(client, function, *args):
    async def run():
        clock = tool.Clock(client)
        await clock.start(bytes(16))
        return await function(clock, *args)

    return asyncio.run(run())


@pytest.mark.parametrize(
    ("now", "offset", "expected"),
    [
        ((21, 28, 0), (10, 1), "22:30"),
        ((21, 28, 59), (10, 1), "22:30"),
        ((22, 59, 30), (10, 1), "00:01"),
        ((12, 0, 0), (35, 0), "08:32"),
        ((12, 0, 0), (0, 1), "12:02"),
    ],
)
def test_ring_time(now, offset, expected):
    config = bytearray(20)
    config[6], config[13] = offset
    assert (
        f"{tool.ring_time(datetime(2026, 12, 23, *now, tzinfo=UTC), config):%H:%M:%S}"
        == f"{expected}:00"
    )


def test_find_slot():
    assert call(FakeAlarmClient(SUNDAY, tool.EMPTY, SUNDAY), tool.find_slot) == 1
    with pytest.raises(tool.ClockError, match="in use"):
        call(FakeAlarmClient(*[SUNDAY] * 16), tool.find_slot)


def test_delete_alarm_after_it_rang():
    client = FakeAlarmClient(SUNDAY, bytes((0, 7, 30, 0, 0)))
    call(client, tool.delete_alarm, 1, bytes((1, 7, 30, 0, 0)))
    assert client.alarms == [SUNDAY] + [tool.EMPTY] * 15


def test_delete_alarm_keeps_a_changed_slot():
    client = FakeAlarmClient(SUNDAY)
    call(client, tool.delete_alarm, 0, bytes((1, 7, 30, 0, 0)))
    assert client.alarms[0] == SUNDAY


@pytest.fixture
def run_test(monkeypatch):
    """Run the test command with a fake clock, connect() fails for the given numbers of the connections."""

    def run(client, wait=lambda prompt: "", failing=()):
        connections = []

        @tool.asynccontextmanager
        async def connect(address, token):
            connections.append(address)
            if len(connections) in failing:
                raise tool.ClockError("Clock not found")
            clock = tool.Clock(client)
            await clock.start(token)
            yield clock

        monkeypatch.setattr(tool, "connect", connect)
        monkeypatch.setattr("builtins.input", wait)
        monkeypatch.setenv("QINGPING_TOKEN", TOKEN.hex())
        return cli(monkeypatch, "test", "-a", "x")

    return run


@pytest.mark.parametrize(("error", "status"), [(None, 0), (KeyboardInterrupt, 130)])
def test_test_command(run_test, error, status):
    client = FakeAlarmClient(SUNDAY)

    def wait(prompt):
        assert client.alarms[1][0] == 1
        if error:
            raise error
        return ""

    assert run_test(client, wait) == status
    assert client.alarms == [SUNDAY] + [tool.EMPTY] * 15


def test_test_command_deletes_the_alarm_if_it_was_not_confirmed(run_test, monkeypatch):
    client = FakeAlarmClient(SUNDAY)
    write_alarm = tool.write_alarm

    async def unconfirmed(clock, slot, entry):
        await write_alarm(clock, slot, entry)
        if entry != tool.EMPTY:
            raise tool.ClockError("The clock did not answer")

    monkeypatch.setattr(tool, "write_alarm", unconfirmed)
    assert run_test(client) == 1
    assert client.alarms == [SUNDAY] + [tool.EMPTY] * 15


def test_test_command_retries_the_cleanup(run_test):
    client = FakeAlarmClient(SUNDAY)
    assert run_test(client, failing=(2, 3)) == 0
    assert client.alarms == [SUNDAY] + [tool.EMPTY] * 15


def test_test_command_reports_a_remaining_alarm(run_test, capsys):
    assert run_test(FakeAlarmClient(SUNDAY), failing=(2, 3, 4)) == 1
    assert "(slot 1) may still be set" in capsys.readouterr().err


def test_test_command_if_alarms_are_off(run_test, capsys):
    client = FakeAlarmClient(SUNDAY, flags=0x10)
    assert run_test(client) == 1
    assert "turned off" in capsys.readouterr().err
    assert client.alarms == [SUNDAY] + [tool.EMPTY] * 15


def test_write_alarm_is_verified():
    with pytest.raises(tool.ClockError, match="did not take over"):
        call(FakeAlarmClient(ignore_writes=True), tool.write_alarm, 0, SUNDAY)
