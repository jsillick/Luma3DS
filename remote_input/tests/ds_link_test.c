// SPDX-License-Identifier: GPL-3.0-or-later
// Native test of ds_link.c: DS local wireless between consoles over UDP. The test plays the other console.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "wifi/ds_link.h"

#define CHECK(x) do { if(!(x)) { printf("check failed: %s (line %d)\n", #x, __LINE__); exit(1); } } while(0)

static const u8 OUR_MAC[6] = {0x34, 1, 2, 3, 4, 5};
static const u8 PEER_MAC[6] = {0x40, 0xF4, 7, 7, 7, 7}, PEER_IP[4] = {192, 168, 1, 50};
static const u8 OTHER_MAC[6] = {0x40, 0xF4, 8, 8, 8, 8}, OTHER_IP[4] = {192, 168, 1, 51};

static struct { u8 mac[6], ip[4]; u16 port; u32 size; u8 data[1024]; } sent[32];
static u32 numSent;
static void send(const u8 mac[6], const u8 ip[4], const u16 port, const void *data, const u32 size)
{
	CHECK(numSent < 32 && size <= 1024);
	memcpy(sent[numSent].mac, mac, 6); memcpy(sent[numSent].ip, ip, 4);
	sent[numSent].port = port; sent[numSent].size = size; memcpy(sent[numSent].data, data, size); numSent++;
}

static u8 packet[1024];
static void receive(const u8 mac[6], const u8 ip[4], DsLinkType type, u8 aid, u16 seq, const void *data, u32 size)
{
	const u32 total = dsLinkEncode(packet, type, aid, seq, 0x00400318, 0x55, data, size);
	dsLinkHandle(mac, ip, packet, total);
}

int main(void)
{
	dsLinkSetSend(send);
	dsLinkStart(OUR_MAC);
	DsLinkParent parents[DS_LINK_MAX_PARENTS];
	DsLinkMsg header;

	// The encoding.
	u32 size = dsLinkEncode(packet, DS_LINK_MP, 3, 0x1234, 0xAABBCCDD, 0x77, "abc", 3);
	CHECK(size == DS_LINK_HEADER_SIZE + 3 && memcmp(packet, "DSL\1", 4) == 0 && packet[4] == DS_LINK_MP && packet[5] == 3);
	const u8 *data = dsLinkDecode(packet, size, &header);
	CHECK(data == packet + 16 && header.seq == 0x1234 && header.ggid == 0xAABBCCDD && header.tgid == 0x77 && header.size == 3);
	CHECK(dsLinkDecode(packet, size - 1, &header) == NULL);         // Cut off.
	packet[3] = 2; CHECK(dsLinkDecode(packet, size, &header) == NULL); packet[3] = 1; // Another version.
	packet[4] = 9; CHECK(dsLinkDecode(packet, size, &header) == NULL); packet[4] = DS_LINK_MP;
	packet[14] = 0x01; packet[15] = 0x02; CHECK(dsLinkDecode(packet, 1024, &header) == NULL); // Too big.

	// A parent announces itself. Its game information is kept for the game's search.
	u8 announce[DS_LINK_ANNOUNCE_SIZE + 3] = {11, 0, 4, DS_LINK_FLAG_ENTRY, 'x', 'y', 'z'};
	receive(PEER_MAC, PEER_IP, DS_LINK_ANNOUNCE, 0, 0, announce, sizeof(announce));
	CHECK(dsLinkGetParents(parents, DS_LINK_MAX_PARENTS) == 1);
	CHECK(memcmp(parents[0].mac, PEER_MAC, 6) == 0 && parents[0].channel == 11 && parents[0].maxChildren == 4);
	CHECK(parents[0].ggid == 0x00400318 && parents[0].tgid == 0x55 && parents[0].infoSize == 3 && memcmp(parents[0].info, "xyz", 3) == 0);
	CHECK(dsLinkPeek() == NULL); // Not for the queue.
	receive(PEER_MAC, PEER_IP, DS_LINK_ANNOUNCE, 0, 0, announce, sizeof(announce)); // Again: still one.
	CHECK(dsLinkGetParents(parents, DS_LINK_MAX_PARENTS) == 1);
	receive(PEER_MAC, PEER_IP, DS_LINK_ANNOUNCE, 1, 0, announce, sizeof(announce)); // Only parents announce.
	receive(OTHER_MAC, OTHER_IP, DS_LINK_ANNOUNCE, 0, 0, announce, 2);              // Too short.
	CHECK(dsLinkGetParents(parents, DS_LINK_MAX_PARENTS) == 1);

	// Our own broadcast, sent back by the access point.
	receive(OUR_MAC, PEER_IP, DS_LINK_ANNOUNCE, 0, 0, announce, sizeof(announce));
	CHECK(dsLinkGetParents(parents, DS_LINK_MAX_PARENTS) == 1);

	// Joining: The child's message goes to the parent's address that we learned.
	CHECK(dsLinkQueue(PEER_MAC, DS_LINK_JOIN, 0, 0, 0x00400318, 0x55, NULL, 0));
	CHECK(numSent == 0); dsLinkTick(16);
	CHECK(numSent == 1 && memcmp(sent[0].mac, PEER_MAC, 6) == 0 && memcmp(sent[0].ip, PEER_IP, 4) == 0 && sent[0].port == DS_LINK_PORT);
	CHECK(dsLinkDecode(sent[0].data, sent[0].size, &header) != NULL && header.type == DS_LINK_JOIN && header.tgid == 0x55);

	// The answer and MP frames go to the game side in order.
	receive(PEER_MAC, PEER_IP, DS_LINK_ACCEPT, 2, 0, NULL, 0);
	static u8 mp[DS_LINK_MAX_DATA]; for(u32 i = 0; i < sizeof(mp); i++) mp[i] = i * 7;
	receive(PEER_MAC, PEER_IP, DS_LINK_MP, 0, 100, mp, sizeof(mp));
	const DsLinkMsg *msg = dsLinkPeek();
	CHECK(msg != NULL && msg->type == DS_LINK_ACCEPT && msg->aid == 2 && memcmp(msg->src, PEER_MAC, 6) == 0);
	dsLinkPop(); msg = dsLinkPeek();
	CHECK(msg != NULL && msg->type == DS_LINK_MP && msg->seq == 100 && msg->size == DS_LINK_MAX_DATA && memcmp(msg->data, mp, sizeof(mp)) == 0);
	dsLinkPop(); CHECK(dsLinkPeek() == NULL); dsLinkPop(); CHECK(dsLinkPeek() == NULL);

	// The reply to it.
	numSent = 0; CHECK(dsLinkQueue(PEER_MAC, DS_LINK_REPLY, 2, 100, 0x00400318, 0x55, "ok", 2)); dsLinkTick(16);
	CHECK(numSent == 1 && dsLinkDecode(sent[0].data, sent[0].size, &header) != NULL && header.type == DS_LINK_REPLY);
	CHECK(header.aid == 2 && header.seq == 100 && memcmp(sent[0].data + 16, "ok", 2) == 0);

	// Nobody known at that address: dropped, not sent.
	numSent = 0; u32 dropped = dsLinkGetStats()->txDropped;
	static const u8 unknown[6] = {0x40, 0xF4, 1, 1, 1, 1};
	CHECK(dsLinkQueue(unknown, DS_LINK_JOIN, 0, 0, 0, 0, NULL, 0)); dsLinkTick(16);
	CHECK(numSent == 0 && dsLinkGetStats()->txDropped == dropped + 1);
	CHECK(!dsLinkQueue(PEER_MAC, DS_LINK_MP, 0, 0, 0, 0, mp, DS_LINK_MAX_DATA + 1));

	// A full queue: the core never waits, it drops. At most 4 sends per tick.
	for(u32 i = 0; i < DS_LINK_TX_SLOTS; i++) CHECK(dsLinkQueue(PEER_MAC, DS_LINK_REPLY, 2, i, 0, 0, NULL, 0));
	CHECK(!dsLinkQueue(PEER_MAC, DS_LINK_REPLY, 2, 99, 0, 0, NULL, 0));
	numSent = 0; dsLinkTick(1); CHECK(numSent == 4); dsLinkTick(1); CHECK(numSent == 8); dsLinkTick(1); CHECK(numSent == 8);
	for(u32 i = 0; i < DS_LINK_RX_SLOTS + 2; i++) receive(PEER_MAC, PEER_IP, DS_LINK_MP, 0, i, "m", 1);
	CHECK(dsLinkGetStats()->rxDropped == 2);
	for(u32 i = 0; i < DS_LINK_RX_SLOTS; i++) { msg = dsLinkPeek(); CHECK(msg != NULL && msg->seq == i); dsLinkPop(); }
	CHECK(dsLinkPeek() == NULL);

	// We host: Announcements to everybody and to each console we know, right away and then every 100 ms.
	const DsLinkAnnounce ours = {1, 3, DS_LINK_FLAG_ENTRY};
	numSent = 0; dsLinkSetAnnounce(0x00400318, 0x99, &ours, "info", 4); dsLinkTick(1);
	CHECK(numSent == 3 && memcmp(sent[0].mac, "\xFF\xFF\xFF\xFF\xFF\xFF", 6) == 0 && memcmp(sent[0].ip, "\xFF\xFF\xFF\xFF", 4) == 0);
	CHECK(memcmp(sent[1].mac, PEER_MAC, 6) == 0 && memcmp(sent[2].mac, OTHER_MAC, 6) == 0);
	data = dsLinkDecode(sent[0].data, sent[0].size, &header);
	CHECK(data != NULL && header.type == DS_LINK_ANNOUNCE && header.aid == 0 && header.tgid == 0x99 && header.size == 8);
	CHECK(data[0] == 1 && data[2] == 3 && data[3] == DS_LINK_FLAG_ENTRY && memcmp(data + 4, "info", 4) == 0);
	dsLinkTick(50); CHECK(numSent == 3); dsLinkTick(50); CHECK(numSent == 6);
	dsLinkStopAnnounce(); dsLinkTick(200); CHECK(numSent == 6);

	// A parent that leaves is gone at once and the game side hears about it.
	receive(PEER_MAC, PEER_IP, DS_LINK_LEAVE, 0, 0, NULL, 0);
	CHECK(dsLinkGetParents(parents, DS_LINK_MAX_PARENTS) == 0);
	msg = dsLinkPeek(); CHECK(msg != NULL && msg->type == DS_LINK_LEAVE); dsLinkReset(); CHECK(dsLinkPeek() == NULL);

	// Parents that stop announcing are forgotten. More parents than places: the oldest goes.
	receive(PEER_MAC, PEER_IP, DS_LINK_ANNOUNCE, 0, 0, announce, sizeof(announce));
	dsLinkTick(DS_LINK_PARENT_MAX_AGE_MS / 2);
	for(u32 i = 0; i < DS_LINK_MAX_PARENTS; i++)
	{
		u8 mac[6] = {0x40, 0xF4, 9, 9, 9, (u8)i};
		receive(mac, OTHER_IP, DS_LINK_ANNOUNCE, 0, 0, announce, sizeof(announce));
	}
	CHECK(dsLinkGetParents(parents, DS_LINK_MAX_PARENTS) == DS_LINK_MAX_PARENTS);
	for(u32 i = 0; i < DS_LINK_MAX_PARENTS; i++) CHECK(memcmp(parents[i].mac, PEER_MAC, 6) != 0);
	dsLinkTick(DS_LINK_PARENT_MAX_AGE_MS + 1);
	CHECK(dsLinkGetParents(parents, DS_LINK_MAX_PARENTS) == 0);

	CHECK(dsLinkGetStats()->invalid == 0);
	dsLinkHandle(PEER_MAC, PEER_IP, (const u8*)"garbage", 7); CHECK(dsLinkGetStats()->invalid == 1);

	printf("OK\n");
	return 0;
}
