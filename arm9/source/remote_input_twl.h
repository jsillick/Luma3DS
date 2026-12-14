// SPDX-License-Identifier: GPL-3.0-or-later
/*
    How to start DSREMOTE.BIN without nds-bootstrap: DS games that are started by the 3DS itself, for example cartridges.

    TwlBg contains Nintendo's DS program that loads a game, turns off everything DS games don't have and then jumps to the
    game on both processors. The loader (Luma3DS) has to
    - put the file into this program so that its first byte gets loaded to DSL_FILE_ADDR,
    - replace its first ARM7 instruction (DSL_ARM7_START) by a jump to boot,
    - change the end of it, only for DS games: Both processors must not write SCFG_EXT but jump to DSL_ARM7_ENTRY or
      DSL_ARM9_ENTRY. r6: The value they would have written (bits 14-15 don't matter), r10: Bit 31 is set if they would not
      have written it, r11: address of the game. DSi titles also have bits 14-15 set, so these can't be used to
      recognize DS games.

    Everything else is done by the program in the file. If it can't work with a game, the game starts normally.
*/
#pragma once

#include <stdint.h>

#define DSL_FILE_MAGIC  (0x46525344u) // "DSRF"
#define DSL_MAGIC       (0x324C5344u) // "DSL2"

#define DSL_FILE_ADDR   (0x02700004u)
#define DSL_ARM7_START  (0x02280200u)
#define DSL_ARM7_ENTRY  (0x0D000000u)
#define DSL_ARM9_ENTRY  (0x0D100000u)

// At the start of the file, followed by the program and the firmware of the Wi-Fi chip.
typedef struct
{
	uint32_t magic;
	uint32_t coreSize;
	uint32_t firmwareSize;
	uint32_t unused;
} DslFile;

// Directly behind DsrHeader (see ds_remote.h) at the start of the program. Older ones have something else there.
typedef struct
{
	uint32_t magic;
	uint32_t boot;  // Address after loading. Subtract startAddr of DsrHeader for the offset in the program.
} DslInfo;
