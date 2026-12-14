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

#include "twl_remote_input.h"
#include "../../agb_remote_input/include/ds_remote.h"
#include "remote_input_twl.h"
#include "memory.h"
#include "crypto.h"
#include "fs.h"

/*
    DS mode starts games with a DS program in TwlBg. It turns off everything that DS games shouldn't use, for example
    the Wi-Fi chip of the 3DS, and then jumps to the game on both processors. We add our file to it and make it jump there
    instead, see remote_input_twl.h. Process9 doesn't check signatures or hashes of the launcher.
*/

// In the root of the SD card because nds-bootstrap uses the same file. Users make it themselves with the tools of
// https://github.com/jsillick/ds-remote-input
#define FILE_PATH            "/DSREMOTE.BIN"
// Tells nds-bootstrap that it must not load it. It can't see the setting of Rosalina.
#define OFF_FILE_PATH        "/DSREMOTE.OFF"

#define LAUNCHER_SIZE        0xB9400
#define ARM7_OFFSET          0x2A000
// A font for the launcher's own screens. It never shows them when the 3DS starts a game.
#define FONT_OFFSET          0x37800
#define FONT_SIZE            0x1A200
// The ARM9i part gets loaded to 0x02700000. It is only used for 4 empty bytes.
#define EXTRA_OFFSET_OFFSET  0x1C0
#define EXTRA_SIZE_OFFSET    0x1CC

static const u8 launcherHash[SHA_256_HASH_SIZE] = {
    0x06, 0xC4, 0xAC, 0x75, 0x56, 0x68, 0x35, 0x18, 0x88, 0x61, 0x21, 0x3C, 0x3B, 0x4C, 0xE5, 0x49,
    0xBF, 0x1F, 0x4F, 0x66, 0x6B, 0xCE, 0x5C, 0x96, 0xDA, 0x39, 0x43, 0x5A, 0xB7, 0x9D, 0xCD, 0xD9
};

// This code is encrypted with AES-CTR. So we can change bits without decrypting it: xor is the old xor the new value.
// Both processors get the same changes: They jump to us before SCFG_EXT gets written. Nintendo clears bits 14-15 of the
// value for DS games because they only get 4 MB. We only clear bit 15 to recognize them. All others have it set, for
// example DSi games and nds-bootstrap. For them our file returns to the instruction after the jump.
static const struct
{
    u32 offset;
    u32 xor;
} launcherPatches[] = {
    // ARM9, 0x02683564
    {0x07364, 0x00BA0102}, // mov r0, #0
    {0x07368, 0xEE87603F}, // bl waitForArm7
    {0x0736C, 0x08A00031}, // bl sendToArm7
    {0x07370, 0x08160937}, // tst r6, #0x8000
    {0x07374, 0x08A0F6FE}, // mov pc, #0x0D100000
    {0x07378, 0x02BAE109}, // tst r10, #0x80000000
    {0x0737C, 0xEC9A7FF7}, // streq r6, [r7, #8] (SCFG_EXT)
    {0x07380, 0x02FEE00B}, // mov lr, r11
    {0x07384, 0xF832E0E1}, // ldmdb sp, {r0-r12}
    {0x07388, 0x0BD000E0}, // bx lr
    // 0x026837CC: Only clear bit 15, not 14
    {0x075CC, 0x00004000}, // .word ~0x8000

    // ARM7, 0x037A3C84
    {0xA5888, 0x081A013E}, // bl waitForArm9
    {0xA588C, 0xE691690A}, // tst r6, #0x8000
    {0xA5890, 0x08A0F437}, // mov pc, #0x0D000000
    {0xA5894, 0x02BAE109}, // tst r10, #0x80000000
    {0xA5898, 0xEC9A7FF7}, // streq r6, [r7, #8] (SCFG_EXT)
    {0xA589C, 0x02FEE00B}, // mov lr, r11
    {0xA58A0, 0xF832E0E1}, // ldmdb sp, {r0-r12}
    {0xA58A4, 0x0BD000E0}, // bx lr
    // 0x037A3EB8
    {0xA5ABC, 0x00000001}, // bicne r0, r0, #0x8000
};

static u8 *findLauncher(u8 *code, u32 codeSize)
{
    static const char pattern[] = "NINTENDO    HNAA";
    u8 *launcher = memsearch(code, pattern, codeSize, sizeof(pattern) - 1);
    if(launcher == NULL || codeSize - (u32)(launcher - code) < LAUNCHER_SIZE) return NULL;

    __attribute__((aligned(4))) u8 hash[SHA_256_HASH_SIZE];
    sha(hash, launcher, LAUNCHER_SIZE, SHA_256_MODE);
    return memcmp(hash, launcherHash, sizeof(hash)) == 0 ? launcher : NULL;
}

void addTwlRemoteInput(u8 *code, u32 codeSize, bool enabled)
{
    const u32 fileSize = getFileSize(FILE_PATH);
    if(fileSize == 0) return;

    bool offFileExists = getFileSize(OFF_FILE_PATH) != 0;
    if(!enabled)
    {
        static const char text[] = "InputRedirection was off when the last DS(i) game was started.\r\n";
        if(!offFileExists) fileWrite(text, OFF_FILE_PATH, sizeof(text) - 1);
        return;
    }
    if(offFileExists) fileDelete(OFF_FILE_PATH);

    u8 *launcher = findLauncher(code, codeSize);
    if(launcher == NULL) return;

    // fileRead() can only read whole files. If the file is invalid only the font is lost.
    u8 *extra = launcher + FONT_OFFSET;
    if(fileSize > FONT_SIZE - 4 || fileRead(extra + 4, FILE_PATH, FONT_SIZE - 4) != fileSize) return;

    const struct
    {
        DslFile file;
        DsrHeader core;
        DslInfo info;
    } *header = (const void *)(extra + 4);
    const u32 bootOffset = header->info.boot - header->core.startAddr;
    if(fileSize < sizeof(*header) || header->file.magic != DSL_FILE_MAGIC || header->core.magic != DSR_MAGIC ||
       header->info.magic != DSL_MAGIC || header->file.coreSize > fileSize - sizeof(DslFile) ||
       header->file.firmwareSize != fileSize - sizeof(DslFile) - header->file.coreSize ||
       bootOffset >= header->file.coreSize || (bootOffset & 3) != 0) return;
    memset(extra, 0, 4);
    *(u32 *)(launcher + EXTRA_OFFSET_OFFSET) = FONT_OFFSET;
    *(u32 *)(launcher + EXTRA_SIZE_OFFSET) = (4 + fileSize + 0x1FF) & ~0x1FF;

    // First ARM7 instruction: b (boot)
    u32 boot = DSL_FILE_ADDR + sizeof(DslFile) + bootOffset;
    *(u32 *)(launcher + ARM7_OFFSET) = 0xEA000000 | ((boot - DSL_ARM7_START - 8) >> 2);

    for(u32 i = 0; i < sizeof(launcherPatches) / sizeof(launcherPatches[0]); i++)
        *(u32 *)(launcher + launcherPatches[i].offset) ^= launcherPatches[i].xor;
}
