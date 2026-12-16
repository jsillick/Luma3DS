#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Puts a WiFi adapter into monitor mode on one channel for ds_raw_input.py.
# Usage: sudo ./setup_monitor.sh wlan0 [channel]   (default channel 6, same as the DS test app)
set -e
IFACE=${1:?usage: $0 <interface> [channel]}
CHANNEL=${2:-6}
PHY=$(basename "$(readlink -f /sys/class/net/$IFACE/phy80211)")

echo "Driver: $(basename "$(readlink -f /sys/class/net/$IFACE/device/driver)")"
iw phy "$PHY" info | grep -q "\* monitor" || { echo "This adapter can't do monitor mode."; exit 1; }

# NetworkManager would take the interface back.
command -v nmcli >/dev/null && nmcli device set "$IFACE" managed no || true
ip link set "$IFACE" down
iw dev "$IFACE" set type monitor
ip link set "$IFACE" up
iw dev "$IFACE" set channel "$CHANNEL"
iw dev "$IFACE" info
echo "Ready. Now: sudo ./ds_raw_input.py --iface $IFACE demo"
