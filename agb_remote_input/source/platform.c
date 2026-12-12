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

// Replacements for the parts of libn3ds that the WiFi code needs.

#include <string.h>
#include "types.h"
#include "data_block.h"
#include "fsutil.h"
#include "svc.h"
#include "drivers/prng.h"

static u32 getRandom(void)
{
    static u32 pos = 0;
    const u32 val = __data_block__.random[pos++ % 14];

    // Makes the result different when all numbers were used. The WiFi code hashes this.
    return val ^ (u32)svcGetSystemTick() ^ (pos << 24);
}

u32 PRNG_GetRand0(void)
{
    return getRandom();
}

u32 PRNG_GetRand1(void)
{
    return getRandom();
}

static const void *findFile(const char *path, u32 *size)
{
    const bool isIni = strcmp(path, "wifi.ini") == 0;
    if(!isIni && strcmp(path, "wifi_fw.bin") != 0) return NULL;

    *size = isIni ? __data_block__.iniSize : __data_block__.fwSize;
    if(*size == 0) return NULL;

    return isIni ? (const void *)__data_block__.ini : __data_block__.fw;
}

// Only the WiFi firmware is opened this way and always read at once.
u32 fOpen(FHandle *hOut, const char *path, u8 mode)
{
    (void)mode;
    *hOut = 0;
    u32 size;

    return findFile(path, &size) == __data_block__.fw ? RES_OK : RES_NOT_FOUND;
}

u32 fRead(FHandle h, void *buf, u32 size, u32 *bytesRead)
{
    if(size > fSize(h)) size = fSize(h);
    memcpy(buf, __data_block__.fw, size);
    *bytesRead = size;

    return RES_OK;
}

u32 fSize(FHandle h)
{
    (void)h;
    return __data_block__.fwSize;
}

u32 fClose(FHandle h)
{
    (void)h;
    return RES_OK;
}

u32 fStat(const char *path, FILINFO *fi)
{
    return findFile(path, &fi->fsize) != NULL ? RES_OK : RES_NOT_FOUND;
}

u32 fsQuickRead(const char *path, void *buf, u32 size)
{
    u32 realSize;
    const void *file = findFile(path, &realSize);
    if(file == NULL) return RES_NOT_FOUND;

    memcpy(buf, file, realSize < size ? realSize : size);
    return RES_OK;
}
