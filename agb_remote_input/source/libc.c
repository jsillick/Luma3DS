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

#include <stdlib.h>
#include <string.h>
#include "types.h"

void *memcpy(void *restrict dst, const void *restrict src, size_t size)
{
    u8 *dst8 = (u8 *)dst;
    const u8 *src8 = (const u8 *)src;

    if((((uintptr_t)dst | (uintptr_t)src) & 3) == 0)
    {
        for(; size >= 4; size -= 4, dst8 += 4, src8 += 4) *(u32 *)dst8 = *(const u32 *)src8;
    }
    while(size-- > 0) *dst8++ = *src8++;

    return dst;
}

void *memmove(void *dst, const void *src, size_t size)
{
    u8 *dst8 = (u8 *)dst;
    const u8 *src8 = (const u8 *)src;

    if(dst8 < src8) while(size-- > 0) *dst8++ = *src8++;
    else while(size-- > 0) dst8[size] = src8[size];

    return dst;
}

void *memset(void *dst, int val, size_t size)
{
    u8 *dst8 = (u8 *)dst;
    while(size-- > 0) *dst8++ = (u8)val;

    return dst;
}

int memcmp(const void *a, const void *b, size_t size)
{
    const u8 *a8 = (const u8 *)a, *b8 = (const u8 *)b;
    for(size_t i = 0; i < size; i++)
        if(a8[i] != b8[i]) return a8[i] - b8[i];

    return 0;
}

void *memchr(const void *data, int val, size_t size)
{
    const u8 *data8 = (const u8 *)data;
    for(size_t i = 0; i < size; i++)
        if(data8[i] == (u8)val) return (void *)&data8[i];

    return NULL;
}

size_t strlen(const char *str)
{
    size_t size = 0;
    while(str[size] != 0) size++;

    return size;
}

int strncmp(const char *a, const char *b, size_t size)
{
    for(size_t i = 0; i < size; i++)
        if(a[i] != b[i] || a[i] == 0) return (u8)a[i] - (u8)b[i];

    return 0;
}

int strcmp(const char *a, const char *b)
{
    return strncmp(a, b, SIZE_MAX);
}

char *strchr(const char *str, int c)
{
    for(; *str != (char)c; str++)
        if(*str == 0) return NULL;

    return (char *)str;
}

static alignas(8) u8 heap[0x8000];
static bool heapUsed = false;

void *malloc(size_t size)
{
    if(heapUsed || size > sizeof(heap)) return NULL;
    heapUsed = true;

    return heap;
}

void free(void *ptr)
{
    if(ptr != NULL) heapUsed = false;
}
