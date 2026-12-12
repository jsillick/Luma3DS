#pragma once

/*
 *   This file is part of open_agb_firm
 *   Copyright (C) 2026 open_agb_firm contributors
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "types.h"
#include "arm11/wifi/ar6k_wmi.h"


#ifdef __cplusplus
extern "C"
{
#endif

// Returns the same errors as ar6k_htc.h or one of these.
#define WIFI_ERR_CONFIG        (8u)  // wifi.ini is missing or invalid.
#define WIFI_ERR_NOT_FOUND     (9u)  // The network was not found.
#define WIFI_ERR_SECURITY      (10u) // The network doesn't support WPA2-PSK with AES or requires WPA3.
#define WIFI_ERR_DISCONNECTED  (11u)
#define WIFI_ERR_HANDSHAKE     (12u) // The AP sent bad keys or security settings.

typedef enum
{
	WIFI_STEP_CONFIG    = 1u,
	WIFI_STEP_SCAN      = 2u,
	WIFI_STEP_CONNECT   = 3u, // Waiting for the AP to accept us.
	WIFI_STEP_MSG1      = 4u, // Waiting for the key exchange.
	WIFI_STEP_MSG3      = 5u, // Waiting for the AP to accept our password.
	WIFI_STEP_CONNECTED = 6u,

	// These are only set by the higher level functions.
	WIFI_STEP_POWER     = 10u, // Before WIFI_STEP_CONFIG.
	WIFI_STEP_FIRMWARE  = 11u,
	WIFI_STEP_SERVICES  = 12u,
	WIFI_STEP_WMI       = 13u,
	WIFI_STEP_IP        = 20u  // After WIFI_STEP_CONNECTED.
} WifiStep;

typedef struct
{
	WifiStep step;
	u16 channel;
	u8 snr;
	bool sentRsnFound;       // Debugging. We know what the chip told the AP.
	u32 disconnectReason;    // See AR6K_PACKET_DISCONNECTED.
	u32 rejectedCmd;         // 0 if none.
	u32 bootStep;            // See Ar6kBootInfo. Only set if WIFI_STEP_FIRMWARE failed.
} WifiStatus;


// Connects to the network from wifi.ini. Call after AR6K_wmiStart().
u32 wifiConnect(void);

// Tells the AP that we are leaving. Without this it may refuse the next connection for a while.
// The chip must still be turned on.
void wifiDisconnect(void);

// Use this instead of AR6K_wmiReceive() while connected. Key changes are handled in here.
u32 wifiReceive(Ar6kEthPacket *const packet, const u32 timeoutMs);

const WifiStatus* wifiGetStatus(void);

// Higher level functions for normal use. These do everything including the network and remote input.

// Returns true if WiFi is set up (wifi.ini exists).
bool wifiIsConfigured(void);

// Turns the chip on, connects and waits until we have an IP address. Turns it off again on errors.
// This takes several seconds and needs the SD card.
u32 wifiStart(void);

// Gets an address and answers packets. Call after wifiConnect() if wifiStart() is not used.
u32 wifiStartNetwork(void);

// Handles received packets. Must be called regularly with the passed time.
// Doesn't wait for packets. Turns WiFi off and returns an error if the connection is lost.
u32 wifiUpdate(const u32 ms);

// Disconnects and turns WiFi off.
void wifiStop(void);

// Returns the IP address or NULL.
const u8* wifiGetIp(void);

#ifdef __cplusplus
} // extern "C"
#endif
