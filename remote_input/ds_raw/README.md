# DS raw input (milestone M0/M1)

Remote input for DS mode without an access point. A Linux PC injects raw 802.11 frames with a Luma3DS
InputRedirection packet inside, and the DS only listens with its original (DS-compatible) WiFi hardware. This
works the same on a DS, DS Lite, DSi and 3DS in DS mode, and needs no WPA, association, DHCP or IP.

This folder is the first test: a standalone homebrew app that shows what arrives, plus the PC sender. Putting the
receiver into nds-bootstrap's DS-only mode (B4DS) comes after this works on hardware.

| Path | What |
|---|---|
| `common/dsri_frame.[ch]` | Frame format and input decoding. Used by the DS; also compiled on the PC by the tests. |
| `test_app/` | `ds_raw_input_test.nds` (BlocksDS + DSWiFi). Custom ARM7 that opens the WiFi RX filter. |
| `pc/ds_raw_input.py` | Sender: `demo`, `bridge` (UDP 4950 → frames) and `sniff`. Standard library only. |
| `pc/setup_monitor.sh` | Puts an adapter into monitor mode on a channel. |
| `tests/test_dsri.py` | Python ↔ C round trip tests. `python3 -m unittest discover -s remote_input/ds_raw/tests` |

## Frame

IEEE 802.11 data frame, FromDS, to `ff:ff:ff:ff:ff:ff`, from and BSSID `02:44:53:52:49:31`, sent at 1 Mbps with
"no ACK". Body: `"DSRI"`, version 1, flags, 16 bit sequence number (little endian), then the 20 (or 12) byte
InputRedirection packet. Each frame is sent twice and every 50 ms, because nothing is acknowledged.

## Trying it

1. **Linux** (VM with USB passthrough or a Pi), Nintendo Wi-Fi USB Connector plugged in (`lsusb`: `0411:008b`):
   ```
   sudo ./pc/setup_monitor.sh wlan0 6
   sudo ./pc/ds_raw_input.py --iface wlan0 sniff --count 20   # The adapter receives?
   sudo ./pc/ds_raw_input.py --iface wlan0 demo               # Sends A, B, SELECT... then a stylus drag
   ```
2. **DS**: copy `ds_raw_input_test.nds` to the R4 (DS Lite) or run it from TWiLight Menu++ (2DS/3DS). It
   listens on channel 6; L/R change the channel.
3. Expected: "Input frames" counts up, Status says RECEIVING, the bottom screen shows the demo's buttons.
   "Lost" should stay low. "All frames" > 0 but no input frames means the DS hears WiFi but not the dongle
   (check channel and that injection works: on a second adapter, `sniff` should show `DSRI input seq …`).
4. Real input: `sudo ./pc/ds_raw_input.py --iface wlan0 bridge` and point any Luma3DS InputRedirection client at
   the Linux machine's IP.

## First hardware results (2DS XL in DS mode, channel 6, 2026-12-16)

- Frames from the dongle reach the 2DS XL. No access point is needed.
- The rt2500usb driver only sends about 8-10 injected frames a second; the kernel logs that its queue "failed to
  flush". Sending faster loses the rest: 1 copy every 10 ms gave 10% received, 1 copy every 125 ms gave 75-85%.
- Distance and the RX filter made no difference.
- So the sender now paces itself (`--pace 8`, the default): a change goes out at once and twice more within
  180 ms, otherwise a keep-alive every 160 ms. `--pace 0` restores the old fixed-rate sending.

- Live control through `bridge` works (tested with the app before keep-alives reused the sequence number; the app now treats a repeated sequence number as a sign of life too). A button held for 20-30 s stays on, even though only ~80% of single
  keep-alive frames arrive. Keep-alives reuse the last sequence number, so "Lost" only counts missed changes.

## Open points

- The dongle's ~10 frames/s limit (rt2500usb queue). A different injection-capable adapter may remove it.
- `prebuilt/` holds a test build for hardware testing; remove it before merging.
- The test app uses DSWiFi for the radio. The nds-bootstrap version needs its own minimal driver (RX only).
