// SPDX-License-Identifier: GPL-3.0-or-later
// GBA side of the link test. See README.md. Buttons don't work here because the test uses them for the data.

#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "font_6x10.h"
#include "../../include/link_test_proto.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;

#define IWRAM_ARM     __attribute__((section(".iwram"), target("arm"), noinline, long_call))
#define REG16(a)      (*(volatile u16*)(0x4000000u + (a)))
#define REG_DISPCNT   REG16(0x000)
#define REG_VCOUNT    REG16(0x006)
#define REG_BG0CNT    REG16(0x008)
#define REG_TM2D      REG16(0x108)
#define REG_TM2CNT    REG16(0x10A)
#define REG_TM3D      REG16(0x10C)
#define REG_TM3CNT    REG16(0x10E)
#define REG_KEYINPUT  REG16(0x130)
#define REG_KEYCNT    REG16(0x132)
#define PALETTE       ((volatile u16*)0x5000000)
#define TILES         ((volatile u16*)0x6000000)
#define MAP           ((volatile u16*)0x6004000)
#define SRAM          ((volatile u8*)0xE000000)

#define CLOCK         (16777216u)
#define TIMEOUT       (CLOCK / 10) // For one byte.
#define THROUGHPUT_SECONDS  (20u)
#define BLOCK_SIZE    (16384u)
#define LATENCY_BYTES (20000u)
#define FRAMES        (600u)
#define FRAME_BYTES   (64u)        // 4 players with 16 bytes, the most a game with the link cable uses per frame.

// So the linker doesn't drop it and tools know which save chip this uses.
__attribute__((used)) static const char g_saveType[] __attribute__((aligned(4))) = "SRAM_V113";

static struct
{
	u32 strobe;
	u32 extra;      // Always set in KEYCNT.
	u32 rngOut, rngIn;
	u32 errors;     // Wrong bytes from the ARM11.
	u32 bytes;
	bool timeout;
} g;

static u32 g_line, g_sramPos;



static void drawChar(const u32 x, const u32 y, const char c)
{
	MAP[y * 32 + x] = (u16)(c - ' ');
}

// To the screen and the save.
static void print(const char *const format, ...)
{
	char text[64];
	va_list args;
	va_start(args, format);
	vsniprintf(text, sizeof(text), format, args);
	va_end(args);

	for(u32 x = 0; x < 30; x++) drawChar(x, g_line, ' ');
	u32 x = 0;
	for(const char *c = text; *c != '\0'; c++)
	{
		if(x < 30) drawChar(x++, g_line, *c);
		SRAM[g_sramPos++] = *c;
	}
	SRAM[g_sramPos++] = '\n';
	SRAM[g_sramPos] = '\0';
	if(g_line < 19) g_line++;
}

static void initScreen(void)
{
	REG_DISPCNT = 0;
	PALETTE[0] = 0;
	PALETTE[1] = 0x7FFF;
	for(u32 c = 0; c < 96; c++)
		for(u32 row = 0; row < 8; row++)
		{
			u32 line = 0;
			for(u32 x = 0; x < 8; x++) if(default_font[(c + 32) * 10 + row + 1] & (0x80u>>x)) line |= 1u<<(4 * x);
			TILES[(c * 32 + row * 4) / 2]     = (u16)line;
			TILES[(c * 32 + row * 4) / 2 + 1] = (u16)(line>>16);
		}
	for(u32 i = 0; i < 32 * 32; i++) MAP[i] = 0;
	REG_BG0CNT = 8u<<8;
	REG_DISPCNT = 1u<<8;
}

static void startClock(void)
{
	REG_TM2CNT = 0;
	REG_TM3CNT = 0;
	REG_TM2D = 0;
	REG_TM3D = 0;
	REG_TM3CNT = 0x84; // Counts the overflows of timer 2.
	REG_TM2CNT = 0x80;
}

IWRAM_ARM static u32 getClock(void)
{
	while(1)
	{
		const u32 high = REG_TM3D;
		const u32 low  = REG_TM2D;
		if(REG_TM3D == high) return high<<16 | low;
	}
}

static void waitVblank(void)
{
	while(REG_VCOUNT >= 160);
	while(REG_VCOUNT < 160);
}

IWRAM_ARM static u32 readInput(void)
{
	while(1)
	{
		// The other side can write while we read. Only use values that are stable.
		const u32 in = REG_KEYINPUT;
		if(REG_KEYINPUT == in) return ~in & LT_MASK;
	}
}

IWRAM_ARM static u32 transfer(const u32 out)
{
	const u32 strobe = g.strobe ^= LT_STROBE;
	REG_KEYCNT = g.extra | LT_LINK | strobe | out;

	for(u32 tries = 0; tries < 64; tries++)
	{
		const u32 in = readInput();
		if((in & (LT_LINK | LT_STROBE)) == (LT_LINK | strobe)) return in & 0xFFu;
	}
	const u32 start = getClock();
	do
	{
		const u32 in = readInput();
		if((in & (LT_LINK | LT_STROBE)) == (LT_LINK | strobe)) return in & 0xFFu;
	} while(getClock() - start < TIMEOUT);

	g.timeout = true;
	return 0;
}

// Returns the longest time for a byte if measure is true.
IWRAM_ARM static u32 transferData(const u32 size, const bool measure)
{
	transfer(LT_CMD_DATA);
	for(u32 i = 0; i < 3; i++) transfer(size>>(8 * i) & 0xFFu);

	u32 longest = 0;
	for(u32 i = 0; i < size && !g.timeout; i++)
	{
		// Same as ltNext(), but that would be Thumb code in ROM.
		u32 x = g.rngOut;
		x ^= x<<13; x ^= x>>17; x ^= x<<5;
		g.rngOut = x;

		const u32 start = (measure ? getClock() : 0);
		const u32 in = transfer(x & 0xFFu);
		if(measure)
		{
			const u32 time = getClock() - start;
			if(time > longest) longest = time;
		}

		x = g.rngIn;
		x ^= x<<13; x ^= x>>17; x ^= x<<5;
		g.rngIn = x;
		if(in != (x & 0xFFu)) g.errors++;
		g.bytes++;
	}

	return longest;
}

static bool enter(const u32 extra)
{
	memset(&g, 0, sizeof(g));
	g.extra  = extra;
	g.rngOut = LT_SEED_GBA;
	g.rngIn  = LT_SEED_ARM11;
	REG_KEYCNT = extra;
	waitVblank(); // Leaves the link if the last test didn't finish.
	waitVblank();
	REG_KEYCNT = extra | LT_ENTER;
	for(u32 i = 0; i < 60; i++)
	{
		const u32 start = getClock();
		while(getClock() - start < CLOCK / 60) if(readInput() == LT_ENTERED) return true;
	}
	REG_KEYCNT = 0;
	return false;
}

static u32 toUs(const u32 clocks)
{
	return (u32)(((uint64_t)clocks * 1000000u + CLOCK - 1) / CLOCK);
}

static bool failed(void)
{
	if(!g.timeout) return false;
	print("FAILED: no answer in 100 ms");
	return true;
}

static void test(void)
{
	// What arrives in each direction without any protocol. Each bit alone for 2 frames.
	u32 ones = 0, zeros = 0;
	for(u32 round = 0; round < 6; round++)
		for(u32 bit = 0; bit < 11; bit++)
		{
			REG_KEYCNT = (u16)(bit < 10 ? 1u<<bit : 0x8000u);
			for(u32 i = 0; i < 2; i++)
			{
				const u32 in = readInput();
				ones  |= in;
				zeros |= ~in & LT_MASK;
				waitVblank();
			}
		}
	REG_KEYCNT = 0;
	print("From 3DS 1:%03lX 0:%03lX", ones, zeros);

	bool ok = enter(0);
	if(!ok)
	{
		print("No link, trying IRQ bit");
		ok = enter(0x4000);
	}
	print("Link: %s", ok ? "OK" : "FAILED");
	if(!ok) return;

	// Speed.
	print("Speed test, %lu s...", (u32)THROUGHPUT_SECONDS);
	u32 seconds = 0, clocks = 0;
	while(seconds < THROUGHPUT_SECONDS && !g.timeout)
	{
		const u32 start = getClock();
		transferData(BLOCK_SIZE, false);
		clocks += getClock() - start;
		while(clocks >= CLOCK) { clocks -= CLOCK; seconds++; }
	}
	const u32 ms = seconds * 1000 + (u32)((uint64_t)clocks * 1000 / CLOCK);
	print("%lu bytes, %lu wrong", g.bytes, g.errors);
	print("%lu bytes/s each way", (u32)((uint64_t)g.bytes * 1000 / ms));
	if(failed()) return;

	// The slowest single byte.
	u32 errors = g.errors;
	u32 time = transferData(LATENCY_BYTES, true);
	print("Slowest byte: %lu us, %lu wrong", toUs(time), g.errors - errors);
	if(failed()) return;

	// Like a game would use it.
	errors = g.errors;
	u32 longest = 0;
	uint64_t sum = 0;
	for(u32 i = 0; i < FRAMES && !g.timeout; i++)
	{
		waitVblank();
		const u32 start = getClock();
		transferData(FRAME_BYTES, false);
		time = getClock() - start;
		sum += time;
		if(time > longest) longest = time;
	}
	print("%lu bytes per frame:", (u32)FRAME_BYTES);
	print(" average %lu us", toUs((u32)(sum / FRAMES)));
	print(" slowest %lu us, %lu wrong", toUs(longest), g.errors - errors);
	if(failed()) return;

	LtStats s;
	transfer(LT_CMD_STATS);
	for(u32 i = 0; i < sizeof(s); i++) ((u8*)&s)[i] = (u8)transfer(0);
	print("3DS: %lu bytes, %lu wrong", s.bytes, s.errors);
	print("To 3DS 1:%04lX 0:%04lX", s.seenOnes, s.seenZeros);
	print("Wi-Fi: %s, core %lu", s.wifi ? "on" : "off", s.core);
	if(failed()) return;

	const bool good = g.errors == 0 && s.errors == 0 && s.bytes == g.bytes;
	print(good ? "RESULT: PASSED" : "RESULT: FAILED");
}

int main(void)
{
	*(volatile u16*)0x4000204 = 0x4317; // Normal ROM and SRAM wait states.
	initScreen();
	startClock();
	print("Link test 1");

	// Remove old results so they can't be mistaken for new ones.
	for(u32 i = g_sramPos; i < 0x8000; i++) SRAM[i] = 0;

	test();
	REG_KEYCNT = 0;

	g_line++;
	print("Done. Take a photo of this.");
	while(1) waitVblank();
}
