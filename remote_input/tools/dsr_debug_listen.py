#!/usr/bin/env python3
# Prints the debug packets the remote input core broadcasts once a second (UDP port 4951, see gameNetDebugTick()).
# Usage: python3 dsr_debug_listen.py [log file]
import socket, struct, sys, time

FLAGS = ["game", "table", "vram", "funcs", "reports", "scanned", "connected", "gave_up"]
log = open(sys.argv[1], "a") if len(sys.argv) > 1 else None
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("", 4951))
last = None
# Requests of the game's wireless manager (WM API IDs), see traceRequest() in game_wm.c.
WM_API = {0: "Initialize", 1: "Reset", 2: "End", 3: "Enable", 4: "Disable", 5: "PowerOn", 6: "PowerOff",
          7: "SetParentParameter", 8: "StartParent", 9: "EndParent", 10: "StartScan", 11: "EndScan",
          12: "StartConnect", 13: "Disconnect", 14: "StartMP", 15: "SetMPData", 16: "EndMP", 17: "StartDCF",
          18: "SetDCFData", 19: "EndDCF", 20: "SetWEPKey", 21: "StartKS", 22: "EndKS", 23: "GetKeySet",
          24: "SetGameInfo", 25: "SetBeaconIndication", 26: "StartTestMode", 27: "StopTestMode",
          28: "VAlarmSetMPData", 29: "SetLifeTime", 30: "MeasureChannel", 31: "InitWirelessCounter",
          32: "GetWirelessCounter", 33: "SetEntry", 34: "AutoDeAuth", 35: "SetMPParameter",
          36: "SetBeaconPeriod", 37: "AutoDisconnect", 38: "StartScanEx", 39: "SetWEPKeyEx",
          40: "SetPowerSaveMode", 41: "StartTestRxMode", 42: "StopTestRxMode", 43: "KickMPParent",
          44: "KickMPChild", 45: "KickMPResume"}
TRACE_WORDS = 1 + 16 + 2 * 13

def trace(data, addr):
    n = len(data) // 4
    w = struct.unpack("<%dI" % n, data[:n * 4])
    lines = [f"{time.strftime('%H:%M:%S')} from {addr[0]} requests #{w[1] & 0xFFFF} dropped {w[1] >> 16}"]
    for i in range((n - 2) // TRACE_WORDS):
        e = w[2 + i * TRACE_WORDS:2 + (i + 1) * TRACE_WORDS]
        api = e[0] & 0xFF
        lines.append(f"  frame {e[0] >> 8} {api} {WM_API.get(api, '?')}: " + " ".join(f"{x:08x}" for x in e[1:17]))
        for j in range(2):
            d = e[17 + j * 13:30 + j * 13]
            if d[0]:
                lines.append(f"      [{d[0]:#x}] " + " ".join(f"{x:08x}" for x in d[1:]))
    return "\n".join(lines)

while True:
    data, addr = s.recvfrom(2048)
    if data[:4] == b"DSRW":
        text = trace(data, addr)
        print(text, flush=True)
        if log:
            log.write(text + "\n")
            log.flush()
        continue
    if len(data) < 512 or data[:4] != b"DSRS":
        continue
    n = min(len(data), 1024) // 4
    w = struct.unpack("<%dI" % n, data[:n * 4]) + (0,) * (256 - n)
    code = struct.pack("<I", w[2]).decode("ascii", "replace")
    flags = [n for i, n in enumerate(FLAGS) if w[4] >> i & 1]
    lines = [
        f"{time.strftime('%H:%M:%S')} from {addr[0]} #{w[1]} game {code} frame {w[3] & 0xFFFFFF} state {w[3] >> 24} valueBits {w[117]:#x} stack {w[118]} memcheck {w[210]}",
        f"  wfc flags {flags} scans {w[5]} connects {w[6]} rx {w[7]} tx {w[8]} dropped {w[9]:#x} requests {w[10]} last api {w[11] & 0xFF} err {w[11] >> 8 & 0xFF}",
        f"  wm ramTable {w[12]:#x} vramTable {w[13]:#x} tries {w[14] & 0xFF} range {w[14] >> 8 & 0xFF} game {w[14] >> 16 & 0xFF} haveOrig {w[14] >> 24 & 0xF} vramStat {w[14] >> 28} status {w[15]:#x}",
        f"  keys count {w[16]} pressed {w[17]:#x} fixedAgain {w[18]} searches {w[19] & 0xFF} pos {w[19] >> 8:#x} arm9 {w[65]:#x}",
        "  patched " + " ".join(f"{a:#x}" for a in w[20:32] if a),
        f"  misses {w[32]}: " + " ".join(f"{a:#x}" for a in w[33:33 + min(w[32], 32)]),
    ]
    for j in range(3):
        a = w[66 + j]
        if a:
            lines.append(f"  around {a:#x} (from {a - 32:#x}): " + " ".join(f"{x:08x}" for x in w[69 + j * 16:85 + j * 16]))
    if n >= 209:
        ip = lambda x: ".".join(str(x >> s & 0xFF) for s in (24, 16, 8, 0))
        lines.append(f"  game frames (total {w[208]}):")
        for i in range(16):
            f = w[128 + i * 5:133 + i * 5]
            if f[0] == 0:
                continue
            d = "tx" if f[0] >> 31 else "rx"
            typ = f[0] >> 12 & 0xFFFF
            size = f[0] & 0xFFF
            if typ == 0x800:
                proto = f[1] & 0xFF
                ports = f"{f[4] >> 16}->{f[4] & 0xFFFF}" if f[4] else ""
                lines.append(f"    {d} ip proto {proto} {ip(f[2])} -> {ip(f[3])} {ports} flags {f[1] >> 8 & 0xFF:#x} size {size}")
            elif typ == 0x806:
                lines.append(f"    {d} arp op {f[1] & 0xFF} {ip(f[2])} asks/tells {ip(f[3])} size {size}")
            else:
                lines.append(f"    {d} type {typ:#06x} size {size}")
    text = "\n".join(lines)
    key = text.split("\n", 1)[1]
    if key != last or w[1] % 10 == 0:
        print(text, flush=True)
        last = key
    if log:
        log.write(text + "\n")
        log.flush()
