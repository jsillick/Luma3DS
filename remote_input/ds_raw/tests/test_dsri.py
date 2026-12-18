#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for the raw input frames. The C side (common/dsri_frame.c, what the DS runs) is compiled for the PC and
fed with frames made by the Python sender, so both ends are checked against each other.

Run: python3 -m unittest discover -s remote_input/ds_raw/tests
"""

import ctypes
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "pc"))

import ds_raw_input as dri  # noqa: E402


class DsriPacket(ctypes.Structure):
    _fields_ = [("seq", ctypes.c_uint16), ("flags", ctypes.c_uint8), ("inputSize", ctypes.c_uint8),
                ("input", ctypes.c_uint8 * 20)]


DSRI_OTHER, DSRI_BEACON, DSRI_DATA, DSRI_INPUT = range(4)


def build_lib():
    cc = shutil.which("cc") or shutil.which("gcc")
    if cc is None:
        return None, None
    tmp = tempfile.mkdtemp()
    lib = os.path.join(tmp, "libdsri.so")
    subprocess.check_call([cc, "-shared", "-fPIC", "-O2", "-Wall", "-Wextra", "-Werror", "-std=c11",
                           "-I", os.path.join(ROOT, "common"), os.path.join(ROOT, "common", "dsri_frame.c"),
                           "-o", lib])
    return ctypes.CDLL(lib), tmp


LIB, LIBDIR = build_lib()


class FakeSock:
    def __init__(self):
        self.frames = []

    def send(self, data):
        self.frames.append(bytes(data))


class PythonSide(unittest.TestCase):
    def test_radiotap(self):
        rt = dri.radiotap_header()
        self.assertEqual(len(rt), 12)
        self.assertEqual(struct.unpack_from("<H", rt, 2)[0], 12)
        self.assertEqual(rt[8], 2)  # 1 Mbps
        self.assertEqual(dri.strip_radiotap(rt + b"xyz"), b"xyz")

    def test_luma_packet_defaults(self):
        pkt = dri.luma_packet()
        hid, touch, cpad, cpp, special = struct.unpack("<IIIII", pkt)
        self.assertEqual(hid, 0xFFF)
        self.assertEqual(touch, 0x2000000)
        self.assertEqual(cpad, 0x800800)
        self.assertEqual(special, 0)

    def test_frame_roundtrip(self):
        pkt = dri.luma_packet(buttons=1 << 3, touch=(0x123, 0x456))
        frame = dri.dsri_frame(0x1234, pkt, flags=5)
        self.assertEqual(len(frame), 24 + 8 + 20)
        self.assertEqual(frame[0], 0x08)
        self.assertEqual(frame[4:10], b"\xff" * 6)
        self.assertEqual(dri.parse_dsri(frame), (0x1234, 5, pkt))

    def test_rejects_others(self):
        frame = bytearray(dri.dsri_frame(1, dri.luma_packet()))
        frame[15] ^= 1
        self.assertIsNone(dri.parse_dsri(bytes(frame)))
        with self.assertRaises(ValueError):
            dri.dsri_frame(1, b"\x00" * 5)

    def test_sender_repeats_and_counts(self):
        sock = FakeSock()
        s = dri.Sender(sock, repeats=3)
        s.send(dri.luma_packet())
        s.send(dri.luma_packet(buttons=1))
        self.assertEqual(len(sock.frames), 6)
        self.assertEqual(sock.frames[0], sock.frames[2])
        seqs = [dri.parse_dsri(dri.strip_radiotap(f))[0] for f in sock.frames]
        self.assertEqual(seqs, [1, 1, 1, 2, 2, 2])

    def test_gap_between_copies(self):
        sock = FakeSock()
        s = dri.Sender(sock, repeats=3, gap=0.01)
        t = __import__("time").monotonic()
        s.send(dri.luma_packet())
        self.assertGreaterEqual(__import__("time").monotonic() - t, 0.019)
        self.assertEqual(len(sock.frames), 3)

    def make_paced(self, rate=8.0):
        sock = FakeSock()
        clock = [100.0]
        paced = dri.Paced(dri.Sender(sock), rate, clock=lambda: clock[0])
        return sock, clock, paced

    def run_paced(self, paced, clock, seconds, step=0.005):
        for _ in range(int(seconds / step)):
            clock[0] += step
            paced.poll()

    def test_paced_change_goes_out_at_once_then_repeats(self):
        sock, clock, paced = self.make_paced()
        a = dri.luma_packet(buttons=1)
        paced.update(a)
        self.assertEqual(len(sock.frames), 1)
        self.run_paced(paced, clock, 0.2)
        seqs = [dri.parse_dsri(dri.strip_radiotap(f))[0] for f in sock.frames]
        self.assertEqual(seqs, [1, 1, 1])  # The repeats reuse the sequence number.

    def test_paced_keepalive_and_rate(self):
        sock, clock, paced = self.make_paced(rate=8.0)
        paced.update(dri.luma_packet())
        self.run_paced(paced, clock, 10.0)
        # 3 for the change, then one every 250 ms.
        self.assertTrue(60 <= len(sock.frames) <= 66, len(sock.frames))
        seqs = {dri.parse_dsri(dri.strip_radiotap(f))[0] for f in sock.frames}
        self.assertEqual(seqs, {1})  # Keep-alives repeat the last change's sequence number.

    def test_paced_never_exceeds_rate(self):
        sock, clock, paced = self.make_paced(rate=8.0)
        for i in range(400):  # A new state every 25 ms for 10 s.
            paced.update(dri.luma_packet(buttons=1 << (i % 12)))
            self.run_paced(paced, clock, 0.025)
        self.assertLessEqual(len(sock.frames), 8 * 10 + dri.Paced.BURST)
        # Every frame sent carries the newest state at that moment, so nothing stale is repeated.
        self.assertGreater(len(sock.frames), 60)

    def test_paced_ignores_changes_the_ds_cannot_see(self):
        sock, clock, paced = self.make_paced()
        paced.update(dri.luma_packet(buttons=1))
        self.run_paced(paced, clock, 0.3)
        n = len(sock.frames)
        for i in range(40):  # Stick noise in the dead zone while A is held, a new packet every 50 ms.
            paced.update(dri.luma_packet(buttons=1, cpad=(0x800 + (i % 7) * 20) | (0x800 - i % 5) << 12))
            self.run_paced(paced, clock, 0.05)
        self.assertLessEqual(len(sock.frames) - n, 14)  # Keep-alives only.

    def test_ds_view_matches_c(self):
        if LIB is None:
            self.skipTest("no C compiler")
        for pkt in [dri.luma_packet(buttons=0x123), dri.luma_packet(cpad=0x300 | 0xD00 << 12),
                    dri.luma_packet(touch=(0x800, 0x400))]:
            buttons, touch = ctypes.c_uint16(), ctypes.c_uint32()
            LIB.dsriDecodeInput(pkt, len(pkt), ctypes.byref(buttons), ctypes.byref(touch))
            self.assertEqual(dri.ds_view(pkt)[0], buttons.value)

    def test_seq_wraps(self):
        sock = FakeSock()
        s = dri.Sender(sock, repeats=1)
        s.seq = 0xFFFF
        s.send(dri.luma_packet())
        self.assertEqual(dri.parse_dsri(dri.strip_radiotap(sock.frames[0]))[0], 0)

    def test_demo_covers_every_button(self):
        names = [n for n, _ in dri.demo_steps()]
        for b in dri.BUTTONS:
            self.assertIn(b, names)

    def test_describe(self):
        self.assertIn("DSRI input seq 7", dri.describe(dri.dsri_frame(7, dri.luma_packet())))
        beacon = bytes([0x80, 0]) + b"\0" * 8 + bytes(range(6)) + b"\0" * 20
        self.assertIn("beacon from 00:01:02:03:04:05", dri.describe(beacon))


@unittest.skipIf(LIB is None, "no C compiler")
class DsSide(unittest.TestCase):
    def parse(self, frame):
        out = DsriPacket()
        kind = LIB.dsriParse(frame, len(frame), ctypes.byref(out))
        return kind, out

    def decode(self, pkt, size=None):
        buttons, touch = ctypes.c_uint16(), ctypes.c_uint32()
        LIB.dsriDecodeInput(pkt, len(pkt) if size is None else size, ctypes.byref(buttons), ctypes.byref(touch))
        return buttons.value, touch.value

    def test_parses_python_frames(self):
        pkt = dri.luma_packet(buttons=0b101, touch=(0x800, 0x400))
        kind, out = self.parse(dri.dsri_frame(0xBEEF, pkt, flags=2))
        self.assertEqual(kind, DSRI_INPUT)
        self.assertEqual(out.seq, 0xBEEF)
        self.assertEqual(out.flags, 2)
        self.assertEqual(out.inputSize, 20)
        self.assertEqual(bytes(out.input), pkt)

    def test_old_12_byte_packets(self):
        pkt = dri.luma_packet(buttons=1)[:12]
        kind, out = self.parse(dri.dsri_frame(1, pkt))
        self.assertEqual(kind, DSRI_INPUT)
        self.assertEqual(out.inputSize, 12)
        self.assertEqual(self.decode(bytes(out.input), 12)[0], 1)

    def test_frame_with_fcs_still_parses(self):
        # Some hardware leaves the 4 byte checksum at the end.
        pkt = dri.luma_packet(buttons=1 << 11)
        kind, out = self.parse(dri.dsri_frame(3, pkt) + b"\xde\xad\xbe\xef")
        self.assertEqual(kind, DSRI_INPUT)
        self.assertEqual(bytes(out.input), pkt)

    def test_kinds(self):
        beacon = bytes([0x80, 0]) + b"\0" * 30
        self.assertEqual(self.parse(beacon)[0], DSRI_BEACON)
        other_data = bytearray(dri.dsri_frame(1, dri.luma_packet()))
        other_data[10] = 0x00
        self.assertEqual(self.parse(bytes(other_data))[0], DSRI_DATA)
        bad_magic = bytearray(dri.dsri_frame(1, dri.luma_packet()))
        bad_magic[24] = ord("X")
        self.assertEqual(self.parse(bytes(bad_magic))[0], DSRI_DATA)
        self.assertEqual(self.parse(b"\x08\x02")[0], DSRI_OTHER)
        ack = bytes([0xD4, 0]) + b"\0" * 30
        self.assertEqual(self.parse(ack)[0], DSRI_OTHER)

    def test_every_button(self):
        for i in range(12):
            self.assertEqual(self.decode(dri.luma_packet(buttons=1 << i)), (1 << i, 0), dri.BUTTONS[i])
        self.assertEqual(self.decode(dri.luma_packet(buttons=0xFFF))[0], 0xFFF)

    def test_touch(self):
        b, t = self.decode(dri.luma_packet(touch=(0x123, 0xABC)))
        self.assertEqual(b, 0)
        self.assertEqual(t, 0x123 | 0xABC << 12 | 1 << 24)
        self.assertEqual(self.decode(dri.luma_packet())[1], 0)

    def test_circle_pad_as_dpad(self):
        RIGHT, LEFT, UP, DOWN = 1 << 4, 1 << 5, 1 << 6, 1 << 7
        def cp(x, y):
            return self.decode(dri.luma_packet(cpad=(0x800 + x) | (0x800 + y) << 12))[0]
        self.assertEqual(cp(0, 0), 0)
        self.assertEqual(cp(300, 0), 0)          # Dead zone
        self.assertEqual(cp(-1500, 0), LEFT)
        self.assertEqual(cp(1500, 0), RIGHT)
        self.assertEqual(cp(0, 1500), UP)
        self.assertEqual(cp(0, -1500), DOWN)
        self.assertEqual(cp(1000, 1000), RIGHT | UP)

    def test_lost(self):
        self.assertEqual(LIB.dsriLost(1, 2), 0)
        self.assertEqual(LIB.dsriLost(1, 5), 3)
        self.assertEqual(LIB.dsriLost(0xFFFF, 1), 1)
        self.assertEqual(LIB.dsriLost(5, 5), 0)
        self.assertEqual(LIB.dsriLost(5, 3), 0)  # Late repeat

    def test_short_input(self):
        self.assertEqual(self.decode(b"\x00" * 8), (0, 0))


if __name__ == "__main__":
    unittest.main()
