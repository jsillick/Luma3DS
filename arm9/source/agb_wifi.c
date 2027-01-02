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

#include "agb_wifi.h"
#include "twl_wifi/gba_wifi.h"
#include "twl_wifi/gen3_link.h"
#include "twl_wifi/wifi_address.h"
#include "memory.h"
#include "wifi_firmware.h"
#include "wifi_settings.h"
#include "fatfs/ff.h"

// Adds our program in pokemon-gen3-3ds-link.bin to AgbBg, see gba_wifi.h for what it needs from us.

#define GBA_CODE_PATH    "sdmc:" GEN3_LINK_FILE
#define FAST_MEM_ADDR    0x100000 // AgbBg copies some of its code here on start.

#define REG_PRNG         (*(vu32 *)0x10011000)

// Opens the file and finds the program for us. Checks that it's for this version of gba_wifi.h. Returns its size and leaves
// the file at its start, or returns 0 if it can't be used.
static u32 openGbaCode(FIL *file, GbwHeader *header)
{
    if(f_open(file, GBA_CODE_PATH, FA_READ) != FR_OK) return 0;

    UINT read;
    Gen3LinkHeader link;
    const bool found = f_read(file, &link, sizeof(link), &read) == FR_OK && read == sizeof(link) &&
                       gen3LinkIsValid(&link, &link.luma, f_size(file)) && f_lseek(file, link.luma.offset) == FR_OK;
    const u32 size = found ? link.luma.size : 0;
    if(size > sizeof(*header) && f_read(file, header, sizeof(*header), &read) == FR_OK && read == sizeof(*header) &&
       header->magic == GBW_MAGIC && size == header->dataAddr - header->runAddr && size % 4 == 0 &&
       ((header->loadAddr | header->runAddr) & 31) == 0 && header->endAddr > header->dataAddr &&
       header->endAddr - header->dataAddr >= sizeof(GbwData) + GBW_MAX_FIRMWARE_SIZE && f_lseek(file, link.luma.offset) == FR_OK)
        return size;

    f_close(file);
    return 0;
}

// The address to ask the router for. 0.0.0.0 without the file.
static void readWantedIp(u8 ip[4])
{
    FIL file;
    char text[DSW_ADDRESS_MAX_SIZE] = {0};
    UINT read = 0;
    if(f_open(&file, "sdmc:" DSW_ADDRESS_FILE, FA_READ) == FR_OK)
    {
        if(f_read(&file, text, sizeof(text), &read) != FR_OK) read = 0;
        f_close(&file);
    }
    dswParseAddress(text, read, ip);
}

// Parameters in the startup code for copying a part of the code to AXIWRAM and clearing the memory behind it.
typedef struct
{
    u32 src;
    u32 size;
    u32 bssAddr;
    u32 bssSize;
} FastMemParams;

static const FastMemParams *findFastMemParams(const u8 *code, u32 codeSize, u32 baseAddr)
{
    for(u32 i = 0; i < 0x400; i += 4)
    {
        const FastMemParams *params = (const FastMemParams *)(code + i);
        u32 offset = params->src - baseAddr;
        if(offset < codeSize && params->size != 0 && params->size <= codeSize - offset &&
           params->bssAddr == FAST_MEM_ADDR + params->size) return params;
    }

    return NULL;
}

static bool isInBlRange(u32 from, u32 to)
{
    s32 distance = (s32)((to & ~1) - (from + 4));
    return distance >= -0x400000 && distance < 0x400000;
}

static void writeThumbBl(u16 *dst, u32 from, u32 to)
{
    u32 distance = (to & ~1) - (from + 4);
    dst[0] = 0xF000 | ((distance >> 12) & 0x7FF);
    dst[1] = 0xF800 | ((distance >> 1) & 0x7FF);
}

static u32 readThumbBl(const u16 *src, u32 from)
{
    s32 distance = (s32)((((u32)src[0] & 0x7FF) << 21) | (((u32)src[1] & 0x7FF) << 10)) >> 9;
    return from + 4 + distance;
}

// file must be open. Leaves it open.
static u32 addGbaCode(FIL *file, const GbwHeader *header, u32 fileSize, Cxi *cxi, u8 *code, u32 codeSize, u32 maxSize, bool remoteInput, const u8 wantedIp[4])
{
    SystemControlInfo *info = &cxi->exHeader.systemControlInfo;
    u32 baseAddr = info->textCodeSet.address;
    u32 fileOffset = header->loadAddr - baseAddr;
    u32 maxCodeSize = maxSize - (u32)(code - (u8 *)cxi);
    if(fileOffset < codeSize + info->bssSize || fileOffset > maxCodeSize ||
       maxCodeSize - fileOffset < fileSize + sizeof(GbwData) + GBW_MAX_FIRMWARE_SIZE + 0x200) return 0;

    const FastMemParams *fastMem = findFastMemParams(code, codeSize, baseAddr);
    if(fastMem == NULL || header->runAddr < fastMem->bssAddr + fastMem->bssSize) return 0;

    // Function that overrides the GBA buttons once per frame. Just before it removes opposite directions:
    // movs r0, #0x40; ands r0, r4; movs r1, #0x20; ands r1, r4; lsls r0, r0, #1; lsrs r1, r1, #1
    static const u8 inputPattern[] = {0x40, 0x20, 0x20, 0x40, 0x20, 0x21, 0x21, 0x40, 0x40, 0x00, 0x49, 0x08};
    u8 *inputOff = memsearch(code, inputPattern, codeSize, sizeof(inputPattern));
    if(inputOff == NULL) return 0;

    // It runs in AXIWRAM
    u32 inputOffset = (u32)(inputOff - code) - (fastMem->src - baseAddr);
    if(inputOffset >= fastMem->size) return 0;
    u32 inputAddr = FAST_MEM_ADDR + inputOffset;

    // Called once per frame and screen to set the framebuffer. Arguments for it and then the call:
    // str r2, [sp]; str r0, [sp, #4]; ldr r2, [sp, #16]; mov r3, lr; mov r0, r5; str r1, [sp, #8]; bl (this one)
    static const u8 presentPattern[] = {0x00, 0x92, 0x01, 0x90, 0x04, 0x9A, 0x73, 0x46, 0x28, 0x46, 0x02, 0x91};
    u8 *presentOff = memsearch(code, presentPattern, codeSize, sizeof(presentPattern));
    if(presentOff == NULL) return 0;

    presentOff += sizeof(presentPattern);
    u32 presentOffset = (u32)(presentOff - code) - (fastMem->src - baseAddr);
    if(presentOffset >= fastMem->size) return 0;
    u32 presentAddr = FAST_MEM_ADDR + presentOffset;

    // The function that is called after the game was loaded. Arguments for the one before it, its result and then the call:
    // bl (other); asrs r0, r0, #31; adds r0, r0, #1; beq (behind it); bl (this one)
    static const u8 loadedPattern[] = {0x12, 0xF0, 0xEA, 0xFD, 0xC0, 0x17, 0x40, 0x1C, 0x29, 0xD0};
    u8 *loadedOff = memsearch(code, loadedPattern, codeSize, sizeof(loadedPattern));
    if(loadedOff == NULL) return 0;

    loadedOff += sizeof(loadedPattern);
    u32 loadedOffset = (u32)(loadedOff - code) - (fastMem->src - baseAddr);
    if(loadedOffset >= fastMem->size) return 0;
    u32 loadedAddr = FAST_MEM_ADDR + loadedOffset;

    // Startup code after the copy to AXIWRAM. The GBA is not running yet:
    // ldr r0, =0x08000D70; bl (this one); ldr r0, [r4]
    static const u8 initPattern[] = {0x24, 0x48, 0x00, 0xF0, 0x21, 0xF9, 0x20, 0x68};
    u8 *initOff = memsearch(code, initPattern, 0x400, sizeof(initPattern));
    if(initOff == NULL) return 0;

    initOff += 2;
    u32 initAddr = baseAddr + (u32)(initOff - code);
    u32 initHook = header->initHook - header->runAddr + header->loadAddr;

    // Variables. The pad state is in the literal pool of the hooked function. Both others are used by the function that checks the events once per frame.
    static const u8 eventPattern[] = {0x1B, 0x48, 0x70, 0xB5, 0x00, 0x25, 0x1B, 0x4C, 0x01, 0x7C, 0x00, 0x29, 0x04, 0xD0,
                                      0x05, 0x74, 0xE0, 0x79, 0x02, 0x21, 0x08, 0x43, 0xE0, 0x71};
    u8 *eventOff = memsearch(code, eventPattern, codeSize, sizeof(eventPattern));
    if(eventOff == NULL || ((u32)(inputOff - code) & 3) != 2 || ((u32)(eventOff - code) & 3) != 0) return 0;

    u32 padState = *(u32 *)(inputOff + 0x36);
    u32 powerEvent = *(u32 *)(eventOff + 0x70);
    u32 state = *(u32 *)(eventOff + 0x74);

    // The notice on the bottom screen: ldr r1, =vars; mov r0, r1; adds r0, #0xD8; bl (update function)
    static const u8 noticePattern[] = {0x0B, 0x49, 0x08, 0x46, 0xD8, 0x30};
    u8 *noticeOff = memsearch(code, noticePattern, codeSize, sizeof(noticePattern));
    if(noticeOff == NULL || ((u32)(noticeOff - code) & 3) != 2) return 0;
    u32 noticeState = *(u32 *)(noticeOff + 0x2E) + 0xD8 + 4;

    u32 fastMemEnd = fastMem->bssAddr + fastMem->bssSize;
    if(padState - FAST_MEM_ADDR >= fastMemEnd - FAST_MEM_ADDR || powerEvent - FAST_MEM_ADDR >= fastMemEnd - FAST_MEM_ADDR ||
       state - FAST_MEM_ADDR >= fastMemEnd - FAST_MEM_ADDR || noticeState - FAST_MEM_ADDR >= fastMemEnd - FAST_MEM_ADDR) return 0;

    // The function for the input does what the 2 replaced instructions did
    if(!isInBlRange(inputAddr, header->inputHook) || !isInBlRange(initAddr, initHook) ||
       !isInBlRange(presentAddr, header->presentHook) || !isInBlRange(loadedAddr, header->loadedHook)) return 0;

    // Nothing else is behind AgbBg yet, so this doesn't matter if it fails
    UINT read;
    if(f_read(file, code + fileOffset, fileSize, &read) != FR_OK || read != fileSize) return 0;

    // Networks or firmware may be missing. It shows a message then
    GbwData *data = (GbwData *)(code + fileOffset + fileSize);
    for(u32 i = 0; i < 16; i++) data->random[i] = REG_PRNG;
    readWifiNetworks(data->networks);
    for(u32 i = 0; i < 4; i++) data->wantedIp[i] = wantedIp[i];
    data->firmwareSize = readWifiFirmware(data->firmware, GBW_MAX_FIRMWARE_SIZE);
    u32 usedSize = fileSize + ((sizeof(GbwData) + data->firmwareSize + 3) & ~3);
    u32 newCodeSize = (fileOffset + usedSize + 0x1FF) & ~0x1FF;

    // The kernel loads everything as one block. This includes .bss now because we are behind it
    memset(code + codeSize, 0, fileOffset - codeSize);
    memset(data->firmware + data->firmwareSize, 0, newCodeSize - (u32)(data->firmware + data->firmwareSize - code));

    GbwHeader *newHeader = (GbwHeader *)(code + fileOffset);
    newHeader->endAddr = header->runAddr + usedSize;
    newHeader->initOriginal = readThumbBl((u16 *)initOff, initAddr) | 1;
    newHeader->presentOriginal = readThumbBl((u16 *)presentOff, presentAddr) | 1;
    newHeader->loadedOriginal = readThumbBl((u16 *)loadedOff, loadedAddr) | 1;
    newHeader->padState = padState;
    newHeader->state = state + 6;
    newHeader->events = powerEvent - 0x14; // The one for the HOME button is in front of it.
    newHeader->noticeState = noticeState;
    newHeader->remoteInput = remoteInput ? 1 : 0;

    writeThumbBl((u16 *)inputOff, inputAddr, header->inputHook);
    writeThumbBl((u16 *)initOff, initAddr, initHook);
    writeThumbBl((u16 *)presentOff, presentAddr, header->presentHook);
    writeThumbBl((u16 *)loadedOff, loadedAddr, header->loadedHook);

    info->dataCodeSet.size += newCodeSize - codeSize;
    info->dataCodeSet.phyRegionSize = (info->dataCodeSet.size + 0xFFF) >> 12;
    info->bssSize = 0;

    u32 mediaUnitShift = 9 + cxi->ncch.flags[6];
    ExeFsHeader *exefs = (ExeFsHeader *)(code - sizeof(ExeFsHeader));
    u32 newCxiSize = (u32)(code - (u8 *)cxi) + newCodeSize;
    exefs->fileHeaders[0].size = newCodeSize;
    cxi->ncch.exeFsSize = (sizeof(ExeFsHeader) + newCodeSize) >> mediaUnitShift;
    cxi->ncch.contentSize = newCxiSize >> mediaUnitShift;

    return newCxiSize;
}

u32 addAgbWifi(Cxi *cxi, u8 *code, u32 codeSize, u32 maxSize, bool remoteInput)
{
    u8 wantedIp[4];
    readWantedIp(wantedIp);

    FIL file;
    GbwHeader header;
    u32 fileSize = openGbaCode(&file, &header);
    if(fileSize == 0) return 0;

    u32 newSize = addGbaCode(&file, &header, fileSize, cxi, code, codeSize, maxSize, remoteInput, wantedIp);
    f_close(&file);
    return newSize;
}
