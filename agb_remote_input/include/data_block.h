/*
*   This file is part of Luma3DS
*   Copyright (C) 2016-2021 Aurora Wright, TuxSH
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
*
*   Additional Terms 7.b and 7.c of GPLv3 apply to this file:
*       * Requiring preservation of specified reasonable legal notices or
*         author attributions in that material or in the Appropriate Legal
*         Notices displayed by works containing it.
*       * Prohibiting misrepresentation of the origin of that material,
*         or requiring that modified versions of such material be marked in
*         reasonable ways as different from the original version.
*/

#pragma once

#include "types.h"

// Everything we need from the SD card. Keep in sync with arm9/source/agb_remote_input.c
typedef struct
{
    u32 iniSize;    // 0 if the file doesn't exist.
    u32 fwSize;     // Same.
    u32 random[14]; // From the hardware generator.
    char ini[1024]; // wifi.ini
    u8 fw[];        // wifi_fw.bin
} DataBlock;
static_assert(sizeof(DataBlock) == 64 + 1024, "Error: DataBlock has the wrong size!");

extern DataBlock __data_block__;
