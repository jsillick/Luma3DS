// SPDX-License-Identifier: GPL-3.0-or-later
/*
    DS local wireless over the home network, see ds_link.h. No hardware access so it can be tested on a PC.

    Who writes what:
      g_rx:       the core adds, the game side takes.
      g_tx:       the game side adds, the core takes.
      g_parents:  the core changes them, the game side copies them.
      g_announce: the game side changes it, the core copies it.
    The structures that both change have a counter that is odd while one side changes them. The other side never waits
    for it: it tries again the next time, because it may have interrupted the change.
*/

#include <string.h>
#include "types.h"
#include "wifi/ds_link.h"

static_assert((DS_LINK_RX_SLOTS & (DS_LINK_RX_SLOTS - 1)) == 0, "Error: DS_LINK_RX_SLOTS must be a power of 2!");
static_assert((DS_LINK_TX_SLOTS & (DS_LINK_TX_SLOTS - 1)) == 0, "Error: DS_LINK_TX_SLOTS must be a power of 2!");

#define MAX_SENDS        (4u)   // Per tick. MP needs them soon, but each one takes a while.
#define PEER_MAX_AGE_MS  (10000u)

typedef struct
{
	u8 dst[6];
	u8 type;
	u8 aid;
	u16 seq;
	u16 tgid;
	u32 ggid;
	u16 size;
	u8 data[DS_LINK_MAX_DATA];
} OutMsg;

typedef struct
{
	bool valid;
	u8 mac[6];
	u8 ip[4];
	u32 ageMs;
} Peer;

static const u8 g_broadcastMac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static const u8 g_broadcastIp[4] = {255, 255, 255, 255};

static u8 g_mac[6];
static DsLinkSendFunc g_send;
static DsLinkStats g_stats;
static Peer g_peers[DS_LINK_MAX_PEERS];

static DsLinkMsg g_rx[DS_LINK_RX_SLOTS];
static OutMsg g_tx[DS_LINK_TX_SLOTS];
static volatile u32 g_rxIn, g_rxOut, g_txIn, g_txOut; // Only ever increased.

static volatile u32 g_parentsGen;
static DsLinkParent g_parents[DS_LINK_MAX_PARENTS];
static bool g_parentValid[DS_LINK_MAX_PARENTS];

static volatile u32 g_announceGen;
static struct
{
	bool active;
	u32 ggid;
	u16 tgid;
	DsLinkAnnounce announce;
	u16 infoSize;
	u8 info[DS_LINK_MAX_INFO];
} g_announce;
static u32 g_announceMs;

static u8 g_packet[DS_LINK_HEADER_SIZE + DS_LINK_MAX_DATA] __attribute__((aligned(4))); // Not on the small stack.

static void put16(u8 *const p, const u32 val)
{
	p[0] = val;
	p[1] = val>>8;
}

static void put32(u8 *const p, const u32 val)
{
	put16(p, val);
	put16(p + 2, val>>16);
}

static u32 get16(const u8 *const p)
{
	return p[0] | (u32)p[1]<<8;
}

static u32 get32(const u8 *const p)
{
	return get16(p) | get16(p + 2)<<16;
}

static void barrier(void)
{
	__asm__ volatile("" ::: "memory");
}

u32 dsLinkEncode(u8 *const out, const DsLinkType type, const u8 aid, const u16 seq, const u32 ggid, const u16 tgid,
                 const void *const data, const u32 size)
{
	out[0] = 'D';
	out[1] = 'S';
	out[2] = 'L';
	out[3] = 1;
	out[4] = type;
	out[5] = aid;
	put16(out + 6, seq);
	put32(out + 8, ggid);
	put16(out + 12, tgid);
	put16(out + 14, size);
	if(size > 0) memcpy(out + DS_LINK_HEADER_SIZE, data, size);
	return DS_LINK_HEADER_SIZE + size;
}

const u8* dsLinkDecode(const u8 *const in, const u32 size, DsLinkMsg *const msg)
{
	if(size < DS_LINK_HEADER_SIZE || in[0] != 'D' || in[1] != 'S' || in[2] != 'L' || in[3] != 1) return NULL;
	const u32 dataSize = get16(in + 14);
	if(dataSize > DS_LINK_MAX_DATA || DS_LINK_HEADER_SIZE + dataSize > size) return NULL;
	if(in[4] < DS_LINK_ANNOUNCE || in[4] > DS_LINK_REPLY) return NULL;

	msg->type = in[4];
	msg->aid  = in[5];
	msg->seq  = get16(in + 6);
	msg->ggid = get32(in + 8);
	msg->tgid = get16(in + 12);
	msg->size = dataSize;
	return in + DS_LINK_HEADER_SIZE;
}

void dsLinkSetSend(const DsLinkSendFunc send)
{
	g_send = send;
}

// ---------------------------------------------------------------------------------------------------------------------
// Core side.
// ---------------------------------------------------------------------------------------------------------------------

void dsLinkStart(const u8 mac[6])
{
	memcpy(g_mac, mac, 6);
}

static void rememberPeer(const u8 mac[6], const u8 ip[4])
{
	Peer *free = NULL, *oldest = &g_peers[0];
	for(u32 i = 0; i < DS_LINK_MAX_PEERS; i++)
	{
		Peer *const peer = &g_peers[i];
		if(peer->valid && memcmp(peer->mac, mac, 6) == 0)
		{
			memcpy(peer->ip, ip, 4); // It may have a new address.
			peer->ageMs = 0;
			return;
		}
		if(!peer->valid && free == NULL) free = peer;
		if(peer->ageMs > oldest->ageMs) oldest = peer;
	}

	Peer *const peer = (free != NULL ? free : oldest);
	peer->valid = true;
	memcpy(peer->mac, mac, 6);
	memcpy(peer->ip, ip, 4);
	peer->ageMs = 0;
}

static const Peer* findPeer(const u8 mac[6])
{
	for(u32 i = 0; i < DS_LINK_MAX_PEERS; i++)
		if(g_peers[i].valid && memcmp(g_peers[i].mac, mac, 6) == 0) return &g_peers[i];
	return NULL;
}

static void beginParents(void)
{
	g_parentsGen++;
	barrier();
}

static void endParents(void)
{
	barrier();
	g_parentsGen++;
}

static void handleAnnounce(const u8 srcMac[6], const DsLinkMsg *const header, const u8 *const data)
{
	if(header->size < DS_LINK_ANNOUNCE_SIZE || header->aid != 0) return;
	const u32 infoSize = header->size - DS_LINK_ANNOUNCE_SIZE;
	if(infoSize > DS_LINK_MAX_INFO) return;

	u32 slot = DS_LINK_MAX_PARENTS, oldest = 0;
	for(u32 i = 0; i < DS_LINK_MAX_PARENTS; i++)
	{
		if(g_parentValid[i] && memcmp(g_parents[i].mac, srcMac, 6) == 0)
		{
			slot = i;
			break;
		}
		if(!g_parentValid[i] && (slot == DS_LINK_MAX_PARENTS || g_parentValid[slot])) slot = i;
		if(g_parents[i].ageMs > g_parents[oldest].ageMs) oldest = i;
	}
	if(slot == DS_LINK_MAX_PARENTS) slot = oldest;

	beginParents();
	DsLinkParent *const parent = &g_parents[slot];
	memcpy(parent->mac, srcMac, 6);
	parent->channel     = get16(data);
	parent->maxChildren = data[2];
	parent->flags       = data[3];
	parent->ggid        = header->ggid;
	parent->tgid        = header->tgid;
	parent->infoSize    = infoSize;
	parent->ageMs       = 0;
	memcpy(parent->info, data + DS_LINK_ANNOUNCE_SIZE, infoSize);
	g_parentValid[slot] = true;
	endParents();
}

static void forgetParent(const u8 mac[6])
{
	for(u32 i = 0; i < DS_LINK_MAX_PARENTS; i++)
	{
		if(!g_parentValid[i] || memcmp(g_parents[i].mac, mac, 6) != 0) continue;
		beginParents();
		g_parentValid[i] = false;
		endParents();
	}
}

void dsLinkHandle(const u8 srcMac[6], const u8 srcIp[4], const u8 *const data, const u32 size)
{
	if(memcmp(srcMac, g_mac, 6) == 0) return; // Our own broadcast, sent back by the access point.

	DsLinkMsg header;
	const u8 *const payload = dsLinkDecode(data, size, &header);
	if(payload == NULL)
	{
		g_stats.invalid++;
		return;
	}
	g_stats.received++;
	rememberPeer(srcMac, srcIp);

	if(header.type == DS_LINK_ANNOUNCE)
	{
		handleAnnounce(srcMac, &header, payload);
		return;
	}
	// A parent that stops says so to everybody who might still see its announcements.
	if(header.type == DS_LINK_LEAVE && header.aid == 0) forgetParent(srcMac);

	if(g_rxIn - g_rxOut >= DS_LINK_RX_SLOTS)
	{
		g_stats.rxDropped++;
		return;
	}
	DsLinkMsg *const msg = &g_rx[g_rxIn % DS_LINK_RX_SLOTS];
	memcpy(msg->src, srcMac, 6);
	memcpy(msg->data, payload, header.size);
	msg->type = header.type;
	msg->aid  = header.aid;
	msg->seq  = header.seq;
	msg->ggid = header.ggid;
	msg->tgid = header.tgid;
	msg->size = header.size;
	barrier();
	g_rxIn++;
}

static void sendAnnounce(void)
{
	const u32 gen = g_announceGen;
	if(gen & 1) return; // Being changed.
	barrier();
	if(!g_announce.active) return;

	u8 data[DS_LINK_ANNOUNCE_SIZE + DS_LINK_MAX_INFO];
	put16(data, g_announce.announce.channel);
	data[2] = g_announce.announce.maxChildren;
	data[3] = g_announce.announce.flags;
	const u32 infoSize = g_announce.infoSize;
	memcpy(data + DS_LINK_ANNOUNCE_SIZE, g_announce.info, infoSize);
	const u32 ggid = g_announce.ggid, tgid = g_announce.tgid;
	barrier();
	if(g_announceGen != gen) return;

	const u32 size = dsLinkEncode(g_packet, DS_LINK_ANNOUNCE, 0, 0, ggid, tgid, data, DS_LINK_ANNOUNCE_SIZE + infoSize);
	g_send(g_broadcastMac, g_broadcastIp, DS_LINK_PORT, g_packet, size);
	// Some networks don't pass on broadcasts. Everybody we know gets it directly too.
	for(u32 i = 0; i < DS_LINK_MAX_PEERS; i++)
		if(g_peers[i].valid) g_send(g_peers[i].mac, g_peers[i].ip, DS_LINK_PORT, g_packet, size);
	g_stats.sent++;
}

void dsLinkTick(const u32 ms)
{
	for(u32 i = 0; i < DS_LINK_MAX_PEERS; i++)
	{
		if(!g_peers[i].valid) continue;
		g_peers[i].ageMs += ms;
		if(g_peers[i].ageMs > PEER_MAX_AGE_MS) g_peers[i].valid = false;
	}

	beginParents();
	for(u32 i = 0; i < DS_LINK_MAX_PARENTS; i++)
	{
		if(!g_parentValid[i]) continue;
		const u32 age = g_parents[i].ageMs + ms;
		g_parents[i].ageMs = age > 0xFFFFu ? 0xFFFFu : age;
		if(age > DS_LINK_PARENT_MAX_AGE_MS) g_parentValid[i] = false;
	}
	endParents();

	if(g_send == NULL) return;

	for(u32 i = 0; i < MAX_SENDS && g_txOut != g_txIn; i++)
	{
		const OutMsg *const out = &g_tx[g_txOut % DS_LINK_TX_SLOTS];
		const Peer *const peer = findPeer(out->dst);
		if(peer == NULL)
		{
			g_stats.txDropped++;
		}
		else
		{
			const u32 size = dsLinkEncode(g_packet, out->type, out->aid, out->seq, out->ggid, out->tgid, out->data,
			                              out->size);
			g_send(peer->mac, peer->ip, DS_LINK_PORT, g_packet, size);
			g_stats.sent++;
		}
		barrier();
		g_txOut++;
	}

	g_announceMs += ms;
	if(g_announceMs >= DS_LINK_ANNOUNCE_MS)
	{
		g_announceMs = 0;
		sendAnnounce();
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Game side.
// ---------------------------------------------------------------------------------------------------------------------

void dsLinkSetAnnounce(const u32 ggid, const u16 tgid, const DsLinkAnnounce *const announce, const void *const info,
                       u32 infoSize)
{
	if(infoSize > DS_LINK_MAX_INFO) infoSize = DS_LINK_MAX_INFO;
	g_announceGen++;
	barrier();
	g_announce.ggid     = ggid;
	g_announce.tgid     = tgid;
	g_announce.announce = *announce;
	g_announce.infoSize = infoSize;
	memcpy(g_announce.info, info, infoSize);
	g_announce.active   = true;
	barrier();
	g_announceGen++;
	g_announceMs = DS_LINK_ANNOUNCE_MS; // Right away.
}

void dsLinkStopAnnounce(void)
{
	g_announceGen++;
	barrier();
	g_announce.active = false;
	barrier();
	g_announceGen++;
}

u32 dsLinkGetParents(DsLinkParent *const out, const u32 max)
{
	const u32 gen = g_parentsGen;
	if(gen & 1) return 0;
	barrier();
	u32 count = 0;
	for(u32 i = 0; i < DS_LINK_MAX_PARENTS && count < max; i++)
		if(g_parentValid[i]) out[count++] = g_parents[i];
	barrier();
	return g_parentsGen == gen ? count : 0;
}

bool dsLinkQueue(const u8 dst[6], const DsLinkType type, const u8 aid, const u16 seq, const u32 ggid, const u16 tgid,
                 const void *const data, const u32 size)
{
	if(size > DS_LINK_MAX_DATA || g_txIn - g_txOut >= DS_LINK_TX_SLOTS)
	{
		g_stats.txDropped++;
		return false;
	}

	OutMsg *const out = &g_tx[g_txIn % DS_LINK_TX_SLOTS];
	memcpy(out->dst, dst, 6);
	out->type = type;
	out->aid  = aid;
	out->seq  = seq;
	out->ggid = ggid;
	out->tgid = tgid;
	out->size = size;
	if(size > 0) memcpy(out->data, data, size);
	barrier();
	g_txIn++;
	return true;
}

const DsLinkMsg* dsLinkPeek(void)
{
	return g_rxOut != g_rxIn ? &g_rx[g_rxOut % DS_LINK_RX_SLOTS] : NULL;
}

void dsLinkPop(void)
{
	if(g_rxOut == g_rxIn) return;
	barrier();
	g_rxOut++;
}

void dsLinkReset(void)
{
	dsLinkStopAnnounce();
	g_rxOut = g_rxIn;
	// Queued messages still go out: only the core may move the end of that queue.
}

const DsLinkStats* dsLinkGetStats(void)
{
	return &g_stats;
}
