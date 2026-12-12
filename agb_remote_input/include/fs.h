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

// There is no file access in AGB_FIRM. These only know the 2 files Luma's Arm9 code passes to us.
typedef u32 FHandle;
typedef struct
{
    u32 fsize;
} FILINFO;

enum
{
    RES_OK = 0u,
    RES_NOT_FOUND = 1u
};

#define FA_READ           (1u)
#define FA_OPEN_EXISTING  (0u)

u32 fOpen(FHandle *hOut, const char *path, u8 mode);
u32 fRead(FHandle h, void *buf, u32 size, u32 *bytesRead);
u32 fSize(FHandle h);
u32 fClose(FHandle h);
u32 fStat(const char *path, FILINFO *fi);
