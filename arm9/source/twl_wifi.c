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

#include "twl_wifi.h"
#include "../../twl_wifi/include/ds_wifi.h"
#include "../../twl_wifi/include/ds_wifi_twl.h"
#include "memory.h"
#include "crypto.h"
#include "twl_wifi_bin.h"

/*
    DS mode starts games with a DS program in TwlBg. It turns off everything that DS games shouldn't use, for example
    the Wi-Fi chip of the 3DS, and then jumps to the game on both processors. We add our program (twl_wifi/) to it and make
    it jump there instead, see ds_wifi_twl.h. Process9 doesn't check signatures or hashes of the launcher.

    Most of its code is encrypted like any DSi title ("modcrypt"), but with the development key: the first 16 bytes of
    its header. The counters are in the header, too. So we decrypt it, look for the code that we change, change it and
    encrypt it again. Other versions of TwlBg, for example ones changed by TWPatch, work as long as that code is the same.
    If anything isn't found, the launcher stays unchanged and DS games start without us.
*/

#define HDR_FLAGS          0x1C   // Bit 1: modcrypt, bit 2: with the development key.
#define HDR_ARM9           0x20   // Offset, entry, address, size.
#define HDR_ARM7           0x30
#define HDR_FAT            0x48   // Offset and size.
#define HDR_ARM9I          0x1C0
#define HDR_ARM7I          0x1D0
#define HDR_ROM_SIZE       0x210
#define HDR_MODCRYPT       0x220  // 2 areas: offset and size.
#define HDR_ARM9_HMAC      0x300  // The first 16 bytes are the counter of area 1.
#define HDR_ARM7_HMAC      0x314  // Area 2.
#define HDR_SIZE           0x1000

#define ARM_B_SELF         0xEAFFFFFEu // b .
#define ARM_BX_LR          0xE12FFF1Eu
#define ARM_BL_MASK        0xFF000000u
#define ARM_BL             0xEB000000u

static inline u32 read32(const u8 *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
}

static inline void write32(u8 *p, u32 val)
{
    p[0] = val;
    p[1] = val >> 8;
    p[2] = val >> 16;
    p[3] = val >> 24;
}

// Index of the only place in code (words, aligned) that matches pattern, where mask has the bits that must match. -1 if
// there are none or more than one.
static s32 findOnce(const u8 *code, u32 size, const u32 *pattern, const u32 *mask, u32 words)
{
    s32 found = -1;
    for(u32 i = 0; i + words * 4 <= size; i += 4)
    {
        u32 j;
        for(j = 0; j < words && ((read32(code + i + j * 4) ^ pattern[j]) & mask[j]) == 0; j++);
        if(j < words) continue;
        if(found >= 0) return -1;
        found = (s32)i;
    }
    return found;
}

#define ANY_BL (ARM_BL)
#define FULL   0xFFFFFFFFu

// The end of the launcher's ARM9 code. Waits for the ARM7, writes SCFG_EXT and jumps to the game.
static const u32 arm9End[] = {
    0xE31A0102, // tst r10, #0x80000000
    0x05876008, // streq r6, [r7, #8] (SCFG_EXT)
    0xE3A00000, // mov r0, #0
    ANY_BL,     // bl waitForArm7
    ANY_BL,     // bl sendToArm7
    0xE1A0E00B, // mov lr, r11
    0xE91D1FFF, // ldmdb sp, {r0-r12}
    0xE35E0000, // cmp lr, #0
    0x112FFF1E, // bxne lr
    ARM_B_SELF,
};
static const u32 arm9EndMask[] = {FULL, FULL, FULL, ARM_BL_MASK, ARM_BL_MASK, FULL, FULL, FULL, FULL, FULL};

// The same in the ARM7 code (in the ARM7i part).
static const u32 arm7End[] = {
    0xE31A0102, // tst r10, #0x80000000
    0x05876008, // streq r6, [r7, #8] (SCFG_EXT)
    ANY_BL,
    0xE1A0E00B, // mov lr, r11
    0xE91D1FFF, // ldmdb sp, {r0-r12}
    0xE35E0000, // cmp lr, #0
    0x112FFF1E, // bxne lr
    ARM_B_SELF,
};
static const u32 arm7EndMask[] = {FULL, FULL, ARM_BL_MASK, FULL, FULL, FULL, FULL, FULL};

// Nintendo clears bits 14-15 of SCFG_EXT for DS games because they only get 4 MB. We only clear bit 15 to recognize them.
// All others have it set, for example DSi games and nds-bootstrap.
static const u32 arm9ExtMask[]  = {0xFFFF3FFF};           // .word ~0xC000 (Thumb code)
static const u32 arm7ExtClear[] = {
    0x15950000, // ldrne r0, [r5]
    0x13C00903, // bicne r0, r0, #0xC000
    0x15850000, // strne r0, [r5]
};
static const u32 fullMask[] = {FULL, FULL, FULL};

typedef struct
{
    u32 offset, size;
} Area;

static bool inside(Area area, u32 total)
{
    return area.offset <= total && area.size <= total - area.offset;
}

static bool overlaps(u32 offset, u32 size, const Area areas[2])
{
    for(u32 i = 0; i < 2; i++)
        if(offset < areas[i].offset + areas[i].size && areas[i].offset < offset + size) return true;
    return false;
}

static Area headerArea(const u8 *launcher, u32 field)
{
    return (Area){read32(launcher + field), read32(launcher + field + 4)};
}

static Area codeArea(const u8 *launcher, u32 field)
{
    return (Area){read32(launcher + field), read32(launcher + field + 12)};
}

// Changes the decrypted code. Returns false without changing anything if the code isn't the expected one.
static bool patchCode(u8 *launcher, Area arm9, Area arm7i)
{
    s32 end9   = findOnce(launcher + arm9.offset, arm9.size, arm9End, arm9EndMask, 10);
    s32 ext9   = findOnce(launcher + arm9.offset, arm9.size, arm9ExtMask, fullMask, 1);
    s32 end7   = findOnce(launcher + arm7i.offset, arm7i.size, arm7End, arm7EndMask, 8);
    s32 ext7   = findOnce(launcher + arm7i.offset, arm7i.size, arm7ExtClear, fullMask, 3);
    if(end9 < 0 || ext9 < 0 || end7 < 0 || ext7 < 0) return false;

    // Both processors jump to us before SCFG_EXT gets written. For other titles our file returns to the instruction
    // after the jump, see launcher.s.
    u8 *p = launcher + arm9.offset + end9;
    const u32 waitForArm7 = read32(p + 3 * 4) + 2; // Each moves up by 2 instructions.
    const u32 sendToArm7  = read32(p + 4 * 4) + 2;
    const u32 newEnd9[10] = {
        0xE3A00000,   // mov r0, #0
        waitForArm7,  // bl waitForArm7
        sendToArm7,   // bl sendToArm7
        0xE3160902,   // tst r6, #0x8000
        0xE3A0F6D1,   // mov pc, #0x0D100000 (DSL_ARM9_ENTRY)
        0xE31A0102,   // tst r10, #0x80000000
        0x05876008,   // streq r6, [r7, #8] (SCFG_EXT)
        0xE1A0E00B,   // mov lr, r11
        0xE91D1FFF,   // ldmdb sp, {r0-r12}
        ARM_BX_LR,
    };
    for(u32 i = 0; i < 10; i++) write32(p + i * 4, newEnd9[i]);

    write32(launcher + arm9.offset + ext9, 0xFFFF7FFF);                // .word ~0x8000

    p = launcher + arm7i.offset + end7;
    const u32 waitForArm9 = read32(p + 2 * 4) + 2;
    const u32 newEnd7[8] = {
        waitForArm9,  // bl waitForArm9
        0xE3160902,   // tst r6, #0x8000
        0xE3A0F40D,   // mov pc, #0x0D000000 (DSL_ARM7_ENTRY)
        0xE31A0102,   // tst r10, #0x80000000
        0x05876008,   // streq r6, [r7, #8] (SCFG_EXT)
        0xE1A0E00B,   // mov lr, r11
        0xE91D1FFF,   // ldmdb sp, {r0-r12}
        ARM_BX_LR,
    };
    for(u32 i = 0; i < 8; i++) write32(p + i * 4, newEnd7[i]);
    write32(launcher + arm7i.offset + ext7 + 4, 0x13C00902);           // bicne r0, r0, #0x8000
    return true;
}

// Returns the font, the launcher's only file. It never shows its own screens when the 3DS starts a game, so our file
// takes its place.
static Area findFont(const u8 *launcher, u32 size)
{
    const Area fat = headerArea(launcher, HDR_FAT);
    if(!inside(fat, size) || fat.size < 8) return (Area){0, 0};
    const u32 start = read32(launcher + fat.offset), end = read32(launcher + fat.offset + 4);
    if(end < start || end > size) return (Area){0, 0};
    return (Area){start, (end - start) & ~0x1FFu};
}

static u8 *findLauncher(u8 *code, u32 codeSize, u32 *size)
{
    static const char pattern[] = "NINTENDO    HNAA";
    u8 *launcher = memsearch(code, pattern, codeSize, sizeof(pattern) - 1);
    if(launcher == NULL) return NULL;

    const u32 left = codeSize - (u32)(launcher - code);
    *size = read32(launcher + HDR_ROM_SIZE);
    return left >= HDR_SIZE && *size >= HDR_SIZE && *size <= left ? launcher : NULL;
}

// En- or decrypts both areas.
static void modcrypt(u8 *launcher, const Area areas[2])
{
    __attribute__((aligned(4))) u8 key[16], ctr[16];
    memcpy(key, launcher, sizeof(key));
    for(u32 i = 0; i < 2; i++)
    {
        memcpy(ctr, launcher + (i == 0 ? HDR_ARM9_HMAC : HDR_ARM7_HMAC), sizeof(ctr));
        if(areas[i].size != 0) twlModcrypt(launcher + areas[i].offset, areas[i].size, key, ctr);
    }
}

void addTwlWifi(u8 *code, u32 codeSize)
{
    u32 size;
    u8 *launcher = findLauncher(code, codeSize, &size);
    if(launcher == NULL) return;

    const u8 flags = launcher[HDR_FLAGS];
    const bool encrypted = (flags & 2) != 0;
    if(encrypted && (flags & 4) == 0) return; // The retail key would need the console's keys.

    const Area arm9 = codeArea(launcher, HDR_ARM9), arm7 = codeArea(launcher, HDR_ARM7), arm7i = codeArea(launcher, HDR_ARM7I);
    const Area crypt[2] = {headerArea(launcher, HDR_MODCRYPT), headerArea(launcher, HDR_MODCRYPT + 8)};
    const Area font = findFont(launcher, size);
    if(!inside(arm9, size) || !inside(arm7, size) || !inside(arm7i, size) || arm7.size < 4 || font.size == 0) return;
    if(encrypted && (!inside(crypt[0], size) || !inside(crypt[1], size) || (crypt[0].size | crypt[1].size) % 16 != 0)) return;
    // Where launcher.s expects them. The first ARM7 instruction and the font are changed without decrypting them.
    if(read32(launcher + HDR_ARM7 + 8) != DSL_ARM7_START || read32(launcher + HDR_ARM9I + 8) != DSL_FILE_ADDR - 4) return;
    if(encrypted && (overlaps(arm7.offset, 4, crypt) || overlaps(font.offset, font.size, crypt))) return;

    // Behind 4 empty bytes: DslFile and the program. The program doesn't get a copy of the firmware of the Wi-Fi chip.
    // It restarts the one that the 3DS side has left in the chip, see AR6K_restartFirmware().
    const u32 programSize = (twl_wifi_bin_size + 3) & ~3;
    if(4 + sizeof(DslFile) + programSize > font.size) return;

    if(encrypted) modcrypt(launcher, crypt);
    const bool patched = patchCode(launcher, arm9, arm7i);
    if(encrypted) modcrypt(launcher, crypt);
    if(!patched) return;

    u8 *extra = launcher + font.offset;
    DslFile *file = (DslFile *)(extra + 4);
    u8 *program = (u8 *)(file + 1);
    memcpy(program, twl_wifi_bin, twl_wifi_bin_size);
    memset(program + twl_wifi_bin_size, 0, programSize - twl_wifi_bin_size);
    file->magic = DSL_FILE_MAGIC;
    file->coreSize = programSize;
    file->reserved[0] = 0;
    file->reserved[1] = 0;

    struct
    {
        DswHeader core;
        DslInfo info;
    } *header = (void *)program;
    // Not done by the program itself because it doesn't have the time, see launcher.s.
    header->info.coreSize = programSize;
    header->info.sum = dswCalcSum(&header->core);

    // The ARM9i part (only 4 empty bytes) gets loaded to DSL_FILE_ADDR - 4. It becomes the file.
    const u32 bootOffset = header->info.boot - header->core.startAddr;
    const u32 fileSize = sizeof(DslFile) + programSize;
    memset(extra, 0, 4);
    write32(launcher + HDR_ARM9I, font.offset);
    write32(launcher + HDR_ARM9I + 12, (4 + fileSize + 0x1FF) & ~0x1FF);

    // First ARM7 instruction: b (boot)
    const u32 boot = DSL_FILE_ADDR + sizeof(DslFile) + bootOffset;
    write32(launcher + arm7.offset, 0xEA000000 | ((boot - DSL_ARM7_START - 8) >> 2));
}
