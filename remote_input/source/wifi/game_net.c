// SPDX-License-Identifier: GPL-3.0-or-later
/*
    Queues between our connection and the game's network code. The core adds received frames and takes the game's frames
    in run(). game_wm.c adds the game's frames in the game's wireless thread and gives received ones to the game in the
    interrupt handler of the host. Both queues have only one writer and one reader, so moving the index is enough.
*/

#include <string.h>
#include "types.h"
#include "wifi/game_net.h"
#include "wifi/net.h"
#include "wifi/input_redirection.h"

#define ETH_TYPE_IPV4     (0x0800u)
#define IP_PROTO_UDP      (17u)
#define MAX_SENDS         (2u) // Per update. Each one takes a while because it's written byte by byte.

static GameFrame g_rx[GAME_NET_RX_SLOTS];
static GameFrame g_tx[GAME_NET_TX_SLOTS];
static volatile u32 g_rxIn, g_rxOut, g_txIn, g_txOut; // Only ever increased.
static volatile bool g_enabled = false;
static GameNetStats g_stats;

static_assert((GAME_NET_RX_SLOTS & (GAME_NET_RX_SLOTS - 1)) == 0, "Error: GAME_NET_RX_SLOTS must be a power of 2!");
static_assert((GAME_NET_TX_SLOTS & (GAME_NET_TX_SLOTS - 1)) == 0, "Error: GAME_NET_TX_SLOTS must be a power of 2!");

void gameNetEnable(const bool on)
{
	// The readers check this first, so they never see the half emptied queues.
	g_enabled = false;
	g_rxOut = g_rxIn;
	g_txOut = g_txIn;
	g_enabled = on;
}

bool gameNetEnabled(void)
{
	return g_enabled;
}

bool gameNetIsOurs(const u16 type, const u8 *const data, const u32 size)
{
	if(type != ETH_TYPE_IPV4 || size < 20 || data[9] != IP_PROTO_UDP) return false;

	const u32 headerSize = (data[0] & 0xFu) * 4;
	if(headerSize < 20 || size < headerSize + 8) return false;
	if((((u32)data[6] & 0x1Fu)<<8 | data[7]) != 0) return false; // Not the first fragment: Only the game sends those.

	const u32 port = (u32)data[headerSize + 2]<<8 | data[headerSize + 3];
	return port == INPUT_REDIRECTION_PORT;
}

void gameNetHandle(const Ar6kEthPacket *const packet)
{
	if(!g_enabled || packet->kind != AR6K_PACKET_DATA) return;
	if(packet->size > GAME_NET_MAX_DATA || gameNetIsOurs(packet->type, packet->data, packet->size)) return;

	if(g_rxIn - g_rxOut >= GAME_NET_RX_SLOTS)
	{
		g_stats.rxDropped++;
		return;
	}

	GameFrame *const frame = &g_rx[g_rxIn % GAME_NET_RX_SLOTS];
	memcpy(frame->dst, packet->dst, 6);
	memcpy(frame->src, packet->src, 6);
	frame->type = packet->type;
	frame->size = packet->size;
	memcpy(frame->data, packet->data, packet->size);
	g_rxIn++;
}

u32 gameNetSend(void)
{
	for(u32 i = 0; i < MAX_SENDS && g_enabled && g_txOut != g_txIn; i++)
	{
		const GameFrame *const frame = &g_tx[g_txOut % GAME_NET_TX_SLOTS];
		const u32 res = AR6K_wmiSend(frame->dst, frame->type, frame->data, frame->size);
		g_txOut++;
		if(res != 0) return res;
		g_stats.sent++;
	}

	return 0;
}

bool gameNetQueue(const u8 dst[6], const u16 type, const void *const data, const u32 size)
{
	if(!g_enabled || size > GAME_NET_MAX_DATA || g_txIn - g_txOut >= GAME_NET_TX_SLOTS)
	{
		g_stats.txDropped++;
		return false;
	}

	GameFrame *const frame = &g_tx[g_txIn % GAME_NET_TX_SLOTS];
	memcpy(frame->dst, dst, 6);
	frame->type = type;
	frame->size = size;
	memcpy(frame->data, data, size);
	g_txIn++;

	return true;
}

const GameFrame* gameNetPeek(void)
{
	return (g_enabled && g_rxOut != g_rxIn ? &g_rx[g_rxOut % GAME_NET_RX_SLOTS] : NULL);
}

void gameNetPop(void)
{
	if(g_rxOut == g_rxIn) return;
	g_rxOut++;
	g_stats.received++;
}

const GameNetStats* gameNetGetStats(void)
{
	return &g_stats;
}

static GameNetDebugFunc g_debugFill, g_debugDefault;
static u32 g_debugMs, g_debugSeq;

void gameNetSetDebug(const GameNetDebugFunc fill)
{
	g_debugFill = fill;
}

void gameNetSetDebugDefault(const GameNetDebugFunc fill)
{
	g_debugDefault = fill;
}

void gameNetDebugTick(const u32 ms)
{
	g_debugMs += ms;
	if(g_debugMs < 1000) return;
	g_debugMs = 0;

	static u32 out[GAME_NET_DEBUG_WORDS]; // Not on the small stack.
	memset(out, 0, sizeof(out));
	out[0] = 0x53525344u; // "DSRS"
	out[1] = g_debugSeq++;
	if(g_debugFill != NULL)         g_debugFill(out);
	else if(g_debugDefault != NULL) g_debugDefault(out);
	netBroadcastUdp(GAME_NET_DEBUG_PORT, out, sizeof(out));
}
