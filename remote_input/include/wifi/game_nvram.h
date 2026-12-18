// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Our own stack for the functions in front of the game's flash functions, see game_nvram_stack.s.
#define GAME_NVRAM_STACK_SIZE (1024)

#ifndef __ASSEMBLER__
#include "types.h"

#ifdef __cplusplus
extern "C"
{
#endif

// The networks of System Settings as the game's Nintendo WFC connections 1-3, see game_nvram.c.

typedef void (*GameNvramRead)(u32 addr, u32 size, u8 *buf);

#define GAME_NVRAM_FOUND    BIT(0) // The functions for the flash were found and changed.
#define GAME_NVRAM_GAVE_UP  BIT(1) // Not found.
#define GAME_NVRAM_VIRTUAL  BIT(2) // The game sees the virtual slots.

typedef struct
{
	u32 flags;        // See GAME_NVRAM_*.
	u32 entries;      // Bit per changed function: read, fast read, page write, page program.
	u32 networks;     // Networks of System Settings shown to the game.
	u32 reads;        // Reads that got virtual slots.
	u32 writes;       // Writes to the slots.
	u32 userIdWrites; // Of them, the ones that changed the WFC user ID in the real flash.
} GameNvramStats;

enum
{
	GAME_NVRAM_PASS   = 0, // Not the DS slots: Write as it is.
	GAME_NVRAM_DROP   = 1, // Only the virtual slot changes.
	GAME_NVRAM_MERGED = 2  // Write the real page with the new WFC user ID instead.
};

// Called through gameNetCheck() once per frame while modern Wi-Fi or remote input is on. Finds and changes the
// functions a part at a time, and again after a soft reset.
void gameNvramCheck(const bool haveNetworks);

const GameNvramStats* gameNvramGetStats(void);

// For the tests.
s32 gameNvramFind(const u32 *const code, const u32 words, const u32 cmd);
bool gameNvramMakeTrampoline(u32 *const t, const u32 *const code);
void gameNvramLoad(const GameNvramRead read);
void gameNvramPatchRead(const u32 addr, u8 *const buf, const u32 size);
u32 gameNvramFilterWrite(const GameNvramRead read, const u32 addr, const u8 *const data, u32 size, u8 *const merged,
                         u32 *const pageAddr);

#ifdef __cplusplus
}
#endif
#endif // __ASSEMBLER__
