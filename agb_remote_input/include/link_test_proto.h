/*
 *   This file is part of Luma3DS
 *   Copyright (C) 2016-2026 Aurora Wright, TuxSH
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
#pragma once

// Test for exchanging data between a GBA game and the ARM11 with the button registers. Shared by the ARM11, the GBA
// program in tools/link_test and the test for the PC.
//
// GBA to ARM11: The game writes KEYCNT, the ARM11 reads the mirror of it (Lgy11.padcnt).
// ARM11 to GBA: The ARM11 overrides the buttons (Lgy11.pad_val), the game reads KEYINPUT.
//
// Both directions use the same 10 bits (in KEYINPUT they are inverted, 0 = set):
//   0-7: data, 8: strobe, 9: link
// The game starts with LT_ENTER and the ARM11 answers with LT_ENTERED. Then for each byte the game flips the strobe, and
// the ARM11 answers with its own byte and the same strobe. Without the link bit the ARM11 shows one bit after the other
// and remembers which bits it has seen from the game.

#include <stdint.h>

#define LT_MASK     (0x3FFu)
#define LT_STROBE   (0x100u)
#define LT_LINK     (0x200u)
#define LT_ENTER    (0x2A5u)
#define LT_ENTERED  (0x25Au)

#define LT_CMD_DATA   (1u) // Then 3 bytes for the size, then pseudorandom data in both directions.
#define LT_CMD_STATS  (2u) // Then the game reads sizeof(LtStats) bytes.

#define LT_SEED_GBA    (0x12345678u)
#define LT_SEED_ARM11  (0x9ABCDEF1u)

// About the Wi-Fi code. See DsrShared and WifiStep.
enum
{
	LT_WIFI_CONNECTED = 0,
	LT_WIFI_RUNS,       // How often it got some time.
	LT_WIFI_TRIES,
	LT_WIFI_STEP,
	LT_WIFI_BOOT_STEP,
	LT_WIFI_ERROR,      // The last one and the step it happened in.
	LT_WIFI_ERROR_STEP,
	LT_WIFI_BAD_CMD,
	LT_WIFI_BAD_STATUS,
	LT_WIFI_CHIP_ID,
	LT_WIFI_REASON,     // For the last disconnect.
	LT_WIFI_THREAD,     // Results of the system calls.
	LT_WIFI_AFFINITY,
	LT_WIFI_STAGE,      // LT_STAGE_...
	LT_WIFI_WORDS
};

enum
{
	LT_STAGE_NONE = 0,
	LT_STAGE_RUNNING,   // Our thread is there.
	LT_STAGE_START,     // It starts the Wi-Fi code.
	LT_STAGE_FIRST_RUN,
	LT_STAGE_LOOP
};

typedef struct
{
	uint32_t seenOnes;  // KEYCNT bits that were 1 at some time.
	uint32_t seenZeros; // Same for 0.
	uint32_t bytes;     // Data bytes received.
	uint32_t errors;    // Data bytes that were wrong.
	uint32_t enters;    // How often the game started the link.
	uint32_t core;      // The one the ARM11 polls on.
	uint32_t wifi[LT_WIFI_WORDS];
} LtStats;

typedef struct
{
	LtStats stats;
	LtStats copy;       // What the game reads. Doesn't change meanwhile.
	uint32_t rngIn, rngOut;
	uint32_t remaining;
	uint32_t state;     // LT_ST_...
	uint32_t pos;
	uint32_t out;       // The buttons that are pressed for the GBA.
} LtArm11;

enum
{
	LT_ST_IDLE = 0,
	LT_ST_CMD,
	LT_ST_SIZE,
	LT_ST_DATA,
	LT_ST_STATS
};

// Xorshift. Never 0.
static inline uint32_t ltNext(uint32_t x)
{
	x ^= x<<13;
	x ^= x>>17;
	x ^= x<<5;
	return x;
}

static inline uint32_t ltAnswer(LtArm11 *const s, const uint32_t in)
{
	switch(s->state)
	{
		case LT_ST_CMD:
			s->pos = 0;
			s->remaining = 0;
			if(in == LT_CMD_DATA) s->state = LT_ST_SIZE;
			else if(in == LT_CMD_STATS)
			{
				s->copy  = s->stats;
				s->state = LT_ST_STATS;
			}
			return in;
		case LT_ST_SIZE:
			s->remaining |= in<<(8 * s->pos);
			if(++s->pos == 3) s->state = (s->remaining != 0 ? LT_ST_DATA : LT_ST_CMD);
			return in;
		case LT_ST_DATA:
			s->rngIn = ltNext(s->rngIn);
			s->stats.bytes++;
			if(in != (s->rngIn & 0xFFu)) s->stats.errors++;
			if(--s->remaining == 0) s->state = LT_ST_CMD;
			s->rngOut = ltNext(s->rngOut);
			return s->rngOut & 0xFFu;
		case LT_ST_STATS:
		{
			const uint32_t val = ((const uint8_t*)&s->copy)[s->pos++];
			if(s->pos == sizeof(LtStats)) s->state = LT_ST_CMD;
			return val;
		}
		default:
			return 0;
	}
}

// Call this all the time with the current KEYCNT and any slow clock for the bits while there is no link.
// Returns the buttons to press.
static inline uint32_t ltArm11Step(LtArm11 *const s, const uint32_t keycnt, const uint32_t slowClock)
{
	const uint32_t in = keycnt & LT_MASK;
	if((in & LT_LINK) == 0 || (s->state == LT_ST_IDLE && in != LT_ENTER))
	{
		s->stats.seenOnes  |= keycnt;
		s->stats.seenZeros |= ~keycnt & 0xFFFFu;
		s->state = LT_ST_IDLE;
		s->out   = 1u<<(slowClock % 10);
	}
	else if(s->state == LT_ST_IDLE)
	{
		s->stats.enters++;
		s->rngIn  = LT_SEED_GBA;
		s->rngOut = LT_SEED_ARM11;
		s->state  = LT_ST_CMD;
		s->out    = LT_ENTERED;
	}
	else if(((in ^ s->out) & LT_STROBE) != 0)
	{
		s->out = LT_LINK | (in & LT_STROBE) | ltAnswer(s, in & 0xFFu);
	}

	return s->out;
}
