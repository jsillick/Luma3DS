#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Send remote input to a DS as raw 802.11 frames, without an access point.

Needs Linux, root, and a WiFi adapter that can inject frames in monitor mode, such as the Nintendo Wi-Fi USB
Connector (rt2500usb driver). See README.md for the setup.

  sudo ./ds_raw_input.py --iface wlan0mon demo      # Presses every button in turn, then drags the stylus.
  sudo ./ds_raw_input.py --iface wlan0mon bridge    # Forwards Luma3DS InputRedirection packets from UDP 4950.
  sudo ./ds_raw_input.py --iface wlan0mon sniff     # Prints the frames around you (beacons, DS local play...).

No dependencies outside the Python standard library.
"""

import argparse
import select
import socket
import struct
import sys
import time

DSRI_ADDR = bytes([0x02, 0x44, 0x53, 0x52, 0x49, 0x31])  # Must match common/dsri_frame.c
BROADCAST = b"\xff" * 6
DSRI_VERSION = 1

# Luma3DS InputRedirection: 0 = pressed for these 12 bits, same order as REG_KEYINPUT on the DS.
BUTTONS = ["A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN", "R", "L", "X", "Y"]
NOTHING_PRESSED = 0xFFF
CPAD_CENTER = 0x800 | 0x800 << 12
SEND_INTERVAL = 0.05   # Apps send their state every 50 ms even if nothing changed.
REPEATS = 2            # Injected frames get no ACK, so every frame goes out this many times.


def radiotap_header(rate_500kbps=2):
    """Radiotap header with a fixed rate (2 = 1 Mbps; the DS only does 1 and 2 Mbps) and "no ACK"."""
    present = (1 << 2) | (1 << 15)  # Rate, TX flags.
    # version, pad, length, present, rate, pad (TX flags must be 2-byte aligned), TX flags.
    return struct.pack("<BBHIBBH", 0, 0, 12, present, rate_500kbps, 0, 0x0008)


def luma_packet(buttons=0, touch=None, cpad=CPAD_CENTER, special=0):
    """A 20 byte Luma3DS InputRedirection packet. buttons: bit set = pressed (DS order).
    touch: (x, y) with 0-0xFFF on each axis, or None."""
    hid = NOTHING_PRESSED & ~buttons & 0xFFF
    t = 0x2000000
    if touch is not None:
        x, y = touch
        t = (x & 0xFFF) | (y & 0xFFF) << 12 | 1 << 24
    return struct.pack("<IIIII", hid, t, cpad, 0x80800081, special)


def dsri_frame(seq, input_packet, flags=0):
    """IEEE 802.11 data frame (FromDS, to broadcast) from DSRI_ADDR with the input in its body."""
    if len(input_packet) not in (12, 20):
        raise ValueError("InputRedirection packets are 12 or 20 bytes")
    seq &= 0xFFFF
    fc = struct.pack("<BB", 0x08, 0x02)        # Data, FromDS.
    hdr = fc + b"\x00\x00" + BROADCAST + DSRI_ADDR + DSRI_ADDR + struct.pack("<H", (seq & 0xFFF) << 4)
    body = b"DSRI" + struct.pack("<BBH", DSRI_VERSION, flags, seq) + input_packet
    return hdr + body


def parse_dsri(frame):
    """Inverse of dsri_frame, for tests and the sniffer. Returns (seq, flags, input) or None."""
    if len(frame) < 24 + 8 + 12 or (frame[0] >> 2 & 3) != 2 or frame[10:16] != DSRI_ADDR:
        return None
    body = frame[24:]
    if body[:4] != b"DSRI" or body[4] != DSRI_VERSION:
        return None
    seq = struct.unpack_from("<H", body, 6)[0]
    return seq, body[5], bytes(body[8:8 + 20])


def ds_view(input_packet):
    """What the DS makes of a packet (same as dsriDecodeInput in common/dsri_frame.c): buttons with the circle pad
    as D-pad, and the touched pixel or None. Small analog changes the DS can't see give the same result."""
    if input_packet is None or len(input_packet) < 12:
        return None
    hid, touch, cpad = struct.unpack_from("<III", input_packet)
    buttons = ~hid & 0xFFF
    x, y = (cpad & 0xFFF) - 0x800, (cpad >> 12 & 0xFFF) - 0x800
    if x * x + y * y >= 400 * 400:
        ax, ay = abs(x), abs(y)
        if ax * 12 > ay * 5:
            buttons |= 1 << 5 if x < 0 else 1 << 4
        if ay * 12 > ax * 5:
            buttons |= 1 << 7 if y < 0 else 1 << 6
    pixel = None
    if touch & 1 << 24:
        pixel = ((touch & 0xFFF) * 256 // 4096, (touch >> 12 & 0xFFF) * 192 // 4096)
    special = input_packet[16] & 7 if len(input_packet) >= 20 else 0
    return buttons, pixel, special


def strip_radiotap(packet):
    if len(packet) < 4 or packet[0] != 0:
        return packet
    length = struct.unpack_from("<H", packet, 2)[0]
    return packet[length:]


class Sender:
    def __init__(self, sock, repeats=REPEATS, rate=2, gap=0.0):
        self.sock = sock
        self.repeats = repeats
        self.gap = gap  # Seconds between the copies of one frame.
        self.radiotap = radiotap_header(rate)
        self.seq = 0
        self.sent = 0

    def send(self, input_packet, new_seq=True):
        if new_seq:
            self.seq = (self.seq + 1) & 0xFFFF
        frame = self.radiotap + dsri_frame(self.seq, input_packet)
        for i in range(self.repeats):
            if i and self.gap:
                time.sleep(self.gap)
            self.sock.send(frame)
            self.sent += 1


class Paced:
    """Keeps the frame rate under what the adapter can really send (the Nintendo Wi-Fi USB Connector manages about
    8-10 injected frames a second with rt2500usb; anything above is lost). A changed input goes out at once and
    again after REPEAT_DELAYS with the same sequence number; an unchanged input only as a keep-alive.

    Call update() whenever the input may have changed and poll() often (every few ms)."""

    REPEAT_DELAYS = (0.06, 0.18)
    KEEPALIVE = 0.16   # The DS releases everything after 0.5 s without a frame: survive two lost keep-alives.
    BURST = 3

    def __init__(self, sender, rate=8.0, clock=time.monotonic):
        self.sender = sender
        self.rate = rate
        self.clock = clock
        self.tokens = float(self.BURST)
        self.last_refill = clock()
        self.last_send = -1e9
        self.state = None
        self.pending = []   # Times at which the current state is repeated.
        self.dropped = 0

    def _refill(self, now):
        self.tokens = min(float(self.BURST), self.tokens + (now - self.last_refill) * self.rate)
        self.last_refill = now

    def _send(self, now, new_seq):
        self.sender.repeats = 1
        self.sender.gap = 0.0
        self.sender.send(self.state, new_seq=new_seq)
        self.tokens -= 1.0
        self.last_send = now

    def update(self, state):
        if ds_view(state) == ds_view(self.state):
            self.state = state  # Same for the DS: no extra frames, the next keep-alive carries it.
            return
        self.state = state
        now = self.clock()
        if self.pending and self.pending[0] <= now:
            self.dropped += 1   # A repeat of the previous state never went out.
        self.pending = [now] + [now + d for d in self.REPEAT_DELAYS]
        self._first = True
        self.poll()

    def poll(self):
        if self.state is None:
            return
        now = self.clock()
        self._refill(now)
        if self.pending and self.pending[0] <= now:
            if self.tokens >= 1.0:
                first = getattr(self, "_first", False)
                self._send(now, new_seq=first)
                self._first = False
                self.pending.pop(0)
            return
        if not self.pending and now - self.last_send >= self.KEEPALIVE and self.tokens >= 1.0:
            # Same sequence number: the DS counts a lost keep-alive as nothing, so "Lost" and "Received %" only
            # show missed input changes.
            self._send(now, new_seq=False)


def open_raw(iface):
    sock = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(0x0003))
    sock.bind((iface, 0))
    return sock


def demo_steps():
    """(description, packet) pairs. Each is held for a moment."""
    for i, name in enumerate(BUTTONS):
        yield name, luma_packet(buttons=1 << i)
    for i in range(0, 0x1000, 0x100):
        yield "touch", luma_packet(touch=(i, 0xFFF - i))
    yield "circle pad left", luma_packet(cpad=0x200 | 0x800 << 12)
    yield "nothing", luma_packet()


def run_demo(sender, hold=0.5, loops=0, interval=SEND_INTERVAL, pace=0.0):
    paced = Paced(sender, pace) if pace > 0 else None
    n = 0
    while loops == 0 or n < loops:
        for name, pkt in demo_steps():
            print(f"{name:16s} seq {sender.seq + 1}", flush=True)
            end = time.monotonic() + hold
            if paced:
                paced.update(pkt)
            while time.monotonic() < end:
                if paced:
                    paced.poll()
                    time.sleep(0.005)
                else:
                    sender.send(pkt)
                    time.sleep(interval)
        n += 1


def run_bridge(sender, host, port, timeout=0.5, pace=0.0):
    """Forward InputRedirection packets. Repeats the last state every 50 ms, like the apps do, and stops after
    `timeout` seconds without a packet so the DS releases everything."""
    udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    udp.bind((host, port))
    print(f"Listening for InputRedirection on {host}:{port}", flush=True)
    paced = Paced(sender, pace) if pace > 0 else None
    last, last_time = None, 0.0
    while True:
        ready, _, _ = select.select([udp], [], [], 0.005 if paced else SEND_INTERVAL)
        now = time.monotonic()
        if ready:
            data, _ = udp.recvfrom(64)
            if len(data) >= 20:
                data = data[:20]
            elif len(data) >= 12:
                data = data[:12]
            else:
                continue
            last, last_time = data, now
            if paced:
                paced.update(data)
            else:
                sender.send(data)
        if paced:
            if last is not None and now - last_time < timeout:
                paced.poll()
        elif not ready and last is not None and now - last_time < timeout:
            sender.send(last)


def describe(frame):
    if len(frame) < 16:
        return f"short frame ({len(frame)} bytes)"
    fc = frame[0]
    ftype, sub = fc >> 2 & 3, fc >> 4
    src = ":".join(f"{b:02x}" for b in frame[10:16])
    kind = {0: "mgmt", 1: "ctrl", 2: "data"}.get(ftype, "?")
    d = parse_dsri(frame)
    if d:
        return f"DSRI input seq {d[0]} from {src}"
    if ftype == 0 and sub == 8:
        return f"beacon from {src} ({len(frame)} bytes)"
    return f"{kind}/{sub} from {src} ({len(frame)} bytes)"


def run_sniff(sock, count=0):
    n = 0
    while count == 0 or n < count:
        print(describe(strip_radiotap(sock.recv(4096))), flush=True)
        n += 1


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--iface", required=True, help="monitor mode interface, e.g. wlan0mon")
    p.add_argument("--repeats", type=int, default=REPEATS)
    p.add_argument("--rate", type=int, default=2, choices=[2, 4], help="2 = 1 Mbps, 4 = 2 Mbps")
    p.add_argument("--gap", type=float, default=0.0, help="milliseconds between the copies of one frame")
    p.add_argument("--pace", type=float, default=8.0,
                   help="most frames per second; changes go out at once, then twice more, plus a keep-alive "
                        "every 250 ms (0 = off: send every update --repeats times)")
    sub = p.add_subparsers(dest="mode", required=True)
    d = sub.add_parser("demo")
    d.add_argument("--hold", type=float, default=0.5)
    d.add_argument("--loops", type=int, default=0, help="0 = forever")
    d.add_argument("--interval", type=float, default=SEND_INTERVAL * 1000, help="milliseconds between updates")
    b = sub.add_parser("bridge")
    b.add_argument("--host", default="0.0.0.0")
    b.add_argument("--port", type=int, default=4950)
    s = sub.add_parser("sniff")
    s.add_argument("--count", type=int, default=0)
    args = p.parse_args(argv)

    sock = open_raw(args.iface)
    try:
        if args.mode == "sniff":
            run_sniff(sock, args.count)
        else:
            sender = Sender(sock, args.repeats, args.rate, args.gap / 1000)
            if args.mode == "demo":
                run_demo(sender, args.hold, args.loops, args.interval / 1000, args.pace)
            else:
                run_bridge(sender, args.host, args.port, pace=args.pace)
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
