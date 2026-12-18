// SPDX-License-Identifier: GPL-3.0-or-later
// Native test of the recording of the game's wireless requests in game_wm.c (debug builds, see traceRequest()).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "types.h"
#include "platform.h"
#include "wifi/game_net.h"
#include "wifi/wifi.h"
#include "wifi/input_redirection.h"

#define GN_TEST
#define GN_TRACE 1
typedef uintptr_t GnWord;
static u8 vramStat = 0;
static u32 regIme = 1, fifoSend;
static u16 fifoCnt;
#define REG_VRAMSTAT       vramStat
#define REG_IME            regIme
#define REG_IPC_FIFO_CNT   fifoCnt
#define REG_IPC_FIFO_SEND  fifoSend
#define GN_ADDR(ptr)       ((GnWord)(ptr))
#define GN_PTR(addr)       ((void*)(GnWord)(addr))
static u32 origCalls[46];
#define GN_CALL_ORIG(id, msg)  (origCalls[id]++, (void)(msg))

DsrShared g_shared;
bool wifiGetAp(Ar6kAp *const out) { (void)out; return false; }
const u8* wifiGetMac(void) { static const u8 mac[6] = {0x34, 1, 2, 3, 4, 5}; return mac; }
static u32 packets, packetSize; static u32 packet[256];
void netBroadcastUdp(const u16 port, const void *const data, const u32 size)
{
	if(port != GAME_NET_DEBUG_PORT || size > sizeof(packet)) exit(2);
	memcpy(packet, data, size); packetSize = size; packets++;
}
u32 AR6K_wmiSend(const u8 dst[6], const u16 type, const void *const data, const u32 size) { (void)dst; (void)type; (void)data; (void)size; return 0; }

#include "../source/arm7/game_wm.c"

#define CHECK(x) do { if(!(x)) { printf("check failed: %s (line %d)\n", #x, __LINE__); exit(1); } } while(0)
#define RAM ((u8*)0x02000000)

int main(void)
{
	if(mmap(RAM, 0x10000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) return 1;

	// Every entry goes through a recording function, and ours still get theirs.
	static GnWord table[46];
	for(u32 i = 0; i < 46; i++) table[i] = EXT_START + 0x100 + i * 0x40;
	table[22] = table[23] = table[21];
	useTable(table);
	for(u32 i = 0; i < 46; i++) CHECK(table[i] == traceFor(i) && table[i] != g_orig[i]);
	CHECK(isOurTable(table));

	// A request with a pointer to the game's memory: SetParentParameter-like.
	u8 *const param = RAM + 0x100, *const msg = RAM + 0x200;
	for(u32 i = 0; i < 48; i++) param[i] = i;
	memset(msg, 0, 64); msg[0] = 7; msg[4] = 0x00; msg[5] = 0x01; msg[6] = 0x00; msg[7] = 0x02; // 0x02000100
	g_shared.frames = 0x123;
	((WmRequestFunc)table[7])(msg);
	CHECK(origCalls[7] == 1);
	// One of ours: StartScanEx without our network goes to the original too, through our handler.
	memset(RAM + 0x300, 0, 64); RAM[0x300] = 38; ((WmRequestFunc)table[38])(RAM + 0x300);
	CHECK(origCalls[38] == 1 && g_shared.net[GN_STAT_REQUESTS] == 1);

	traceSend();
	CHECK(packets == 1 && packet[0] == 0x57525344u && packetSize == (2 + 2 * TRACE_WORDS) * 4);
	const u32 *e = &packet[2];
	CHECK(e[0] == (7 | 0x123<<8) && e[1] == 7 && e[2] == 0x02000100);
	CHECK(e[1 + TRACE_MSG_WORDS] == 0x02000100 && e[2 + TRACE_MSG_WORDS] == 0x03020100);
	e += TRACE_WORDS; CHECK((e[0] & 0xFF) == 38);
	traceSend(); CHECK(packets == 1); // Nothing new.

	// More than fits: the oldest stay, the rest are counted.
	for(u32 i = 0; i < TRACE_SLOTS + 3; i++) ((WmRequestFunc)table[5])(msg);
	CHECK(g_traceDropped == 3);
	for(u32 i = 0; i < 4; i++) traceSend();
	CHECK(packets == 5 && (packet[1]>>16) == 3 && packetSize == (2 + 1 * TRACE_WORDS) * 4);

	printf("OK\n");
	return 0;
}
