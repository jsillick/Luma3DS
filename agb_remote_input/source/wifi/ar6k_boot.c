/*
 *   This file is part of open_agb_firm
 *   Copyright (C) 2026 open_agb_firm contributors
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

// The boot sequence matches what the NWM system module does on cold boot.

#include <stdlib.h>
#include "types.h"
#include "arm11/wifi/ar6k_boot.h"
#include "arm11/wifi/ar6k_sdio.h"
#include "arm11/drivers/timer.h"
#include "fs.h"


// Function 1 registers.
#define REG_MBOX0             (0x0FFu) // Last byte of the mailbox 0 window.
#define REG_ERROR_INT_STATUS  (0x402u)
#define REG_LOOKAHEAD_VALID   (0x405u)
#define REG_BMI_CREDITS       (0x450u) // Reading decrements the counter.

#define ERROR_INT_TX_OVERFLOW (1u)

// Boot ROM commands.
#define BMI_DONE              (1u)
#define BMI_WRITE_MEMORY      (3u)
#define BMI_EXECUTE           (4u)
#define BMI_READ_SOC_REG      (6u)
#define BMI_WRITE_SOC_REG     (7u)
#define BMI_GET_TARGET_ID     (8u)
#define BMI_LZ_STREAM_START   (13u)
#define BMI_LZ_DATA           (14u)
#define BMI_MAX_DATA          (500u)

// Chip internal registers.
#define SOC_CPU_CLOCK         (0x4020u)
#define SOC_SYSTEM_SLEEP      (0x40C4u)
#define SOC_LOCAL_SCRATCH0    (0x180C0u)

// Host interest area offsets.
#define HI_APP_HOST_INTEREST  (0x00u) // HTC protocol version.
#define HI_OPTION_FLAG        (0x10u)
#define HI_DSET_LIST_HEAD     (0x18u)
#define HI_BOARD_DATA         (0x54u)
#define HI_BOARD_DATA_INITED  (0x58u)
#define HI_MBOX_IO_BLOCK_SIZE (0x6Cu)

#define BOARD_VERSION         (0x10u) // Offset in the board data.

#define STUB_EXEC_OFFSET      (0x400000u) // RAM is mirrored here for code.

#define FW_MAGIC              (0x57463641u) // "A6FW"
#define FW_MAX_SIZE           (0x20000u)

enum
{
	FW_MAIN      = 0u, // Compressed.
	FW_DATA      = 1u,
	FW_STUB      = 2u,
	FW_STUB_ARGS = 3u,
	FW_NUM_PARTS = 4u
};

typedef struct
{
	u32 magic;
	struct
	{
		u32 addr;
		u32 size;
	} parts[FW_NUM_PARTS];
	u8 data[];
} FwFile;
static_assert(sizeof(FwFile) == 36, "Error: FwFile has the wrong size!");

#define TRY(expr)  do {const u32 tryRes = (expr); if(tryRes != 0) return tryRes;} while(0)



// Waits until the register is not 0 (after masking).
static u32 waitReg(const u32 reg, const u8 mask)
{
	for(u32 tries = 2000; tries > 0; tries--)
	{
		u8 val;
		TRY(AR6K_read8(1, reg, &val));
		if(val & mask) return 0;

		TIMER_sleepMs(1);
	}

	return AR6K_ERR_TIMEOUT;
}

static u32 mboxWrite(const void *const data, const u32 size)
{
	const u8 *const data8 = (const u8*)data;
	for(u32 i = 0; i < size; i++) TRY(AR6K_write8(1, REG_MBOX0, data8[i]));

	return 0;
}

u32 AR6K_mboxRead32(u32 *const out)
{
	// The bit means at least 4 bytes are available so only check once per word.
	TRY(waitReg(REG_LOOKAHEAD_VALID, 1));

	u32 val = 0;
	for(u32 i = 0; i < 4; i++)
	{
		u8 tmp;
		TRY(AR6K_read8(1, REG_MBOX0, &tmp));
		val |= (u32)tmp<<(8 * i);
	}
	*out = val;

	return 0;
}

static u32 bmiCmd(const u32 *const cmd, const u32 words, const void *const data, const u32 size)
{
	// The boot ROM grants a credit when it's ready for a command.
	TRY(waitReg(REG_BMI_CREDITS, 0xFF));
	TRY(mboxWrite(cmd, words * 4));
	TRY(mboxWrite(data, size));

	u8 err;
	TRY(AR6K_read8(1, REG_ERROR_INT_STATUS, &err));
	return (err & ERROR_INT_TX_OVERFLOW ? AR6K_ERR_OVERFLOW : 0);
}

u32 AR6K_bmiGetTargetId(u32 *const version, u32 *const type)
{
	const u32 cmd = BMI_GET_TARGET_ID;
	TRY(bmiCmd(&cmd, 1, NULL, 0));

	*type = 0;
	TRY(AR6K_mboxRead32(version));
	if(*version != 0xFFFFFFFFu) return 0;

	// Extended format: Size (including itself), version, type.
	u32 size;
	TRY(AR6K_mboxRead32(&size));
	TRY(AR6K_mboxRead32(version));
	return AR6K_mboxRead32(type);
}

static u32 bmiWriteMem(u32 addr, const u8 *data, u32 size)
{
	while(size > 0)
	{
		const u32 chunk = (size > BMI_MAX_DATA ? BMI_MAX_DATA : size);
		const u32 cmd[3] = {BMI_WRITE_MEMORY, addr, chunk};
		TRY(bmiCmd(cmd, 3, data, chunk));

		addr += chunk;
		data += chunk;
		size -= chunk;
	}

	return 0;
}

static u32 bmiWriteMem32(const u32 addr, const u32 val)
{
	return bmiWriteMem(addr, (const u8*)&val, 4);
}

static u32 bmiLzStart(const u32 addr)
{
	const u32 cmd[2] = {BMI_LZ_STREAM_START, addr};
	return bmiCmd(cmd, 2, NULL, 0);
}

static u32 bmiWriteLz(const u32 addr, const u8 *data, u32 size)
{
	TRY(bmiLzStart(addr));
	while(size > 0)
	{
		const u32 chunk = (size > BMI_MAX_DATA ? BMI_MAX_DATA : size);
		const u32 cmd[2] = {BMI_LZ_DATA, chunk};
		TRY(bmiCmd(cmd, 2, data, chunk));

		data += chunk;
		size -= chunk;
	}

	// Starting another stream makes the boot ROM flush its caches.
	return bmiLzStart(0);
}

static u32 bmiExecute(const u32 addr, const u32 arg, u32 *const result)
{
	const u32 cmd[3] = {BMI_EXECUTE, addr, arg};
	TRY(bmiCmd(cmd, 3, NULL, 0));
	return AR6K_mboxRead32(result);
}

static u32 bmiWriteReg(const u32 addr, const u32 val)
{
	const u32 cmd[3] = {BMI_WRITE_SOC_REG, addr, val};
	return bmiCmd(cmd, 3, NULL, 0);
}

static u32 bmiSetRegBits(const u32 addr, const u32 bits)
{
	const u32 cmd[2] = {BMI_READ_SOC_REG, addr};
	u32 val;
	TRY(bmiCmd(cmd, 2, NULL, 0));
	TRY(AR6K_mboxRead32(&val));
	return bmiWriteReg(addr, val | bits);
}

static bool fwValid(const FwFile *const fw, const u32 fileSize)
{
	if(fileSize < sizeof(FwFile) || fw->magic != FW_MAGIC) return false;

	u32 left = fileSize - sizeof(FwFile);
	for(u32 i = 0; i < FW_NUM_PARTS; i++)
	{
		const u32 size = fw->parts[i].size;
		if(size == 0 || size > left) return false;
		left -= size;
	}

	return left == 0;
}

static FwFile* loadFw(const char *const path)
{
	FHandle f;
	if(fOpen(&f, path, FA_OPEN_EXISTING | FA_READ) != RES_OK) return NULL;

	FwFile *fw = NULL;
	const u32 size = fSize(f);
	if(size <= FW_MAX_SIZE && (fw = (FwFile*)malloc(size)) != NULL)
	{
		u32 read = 0;
		if(fRead(f, fw, size, &read) != RES_OK || read != size || !fwValid(fw, size))
		{
			free(fw);
			fw = NULL;
		}
	}
	fClose(f);

	return fw;
}

static u32 uploadAndStart(const FwFile *const fw, Ar6kBootInfo *const info)
{
	const u8 *data[FW_NUM_PARTS];
	data[0] = fw->data;
	for(u32 i = 1; i < FW_NUM_PARTS; i++) data[i] = data[i - 1] + fw->parts[i - 1].size;

	// Keep the chip awake during the upload. There is no sleep handling yet so it stays this way.
	info->step = 1;
	TRY(bmiSetRegBits(SOC_LOCAL_SCRATCH0, 1u<<3));
	TRY(bmiSetRegBits(SOC_SYSTEM_SLEEP, 1));

	info->step = 2;
	TRY(bmiWriteMem32(AR6K_HOST_INTEREST + HI_APP_HOST_INTEREST, 2));
	u32 options;
	TRY(AR6K_diagRead32(AR6K_HOST_INTEREST + HI_OPTION_FLAG, &options));
	TRY(bmiWriteMem32(AR6K_HOST_INTEREST + HI_OPTION_FLAG, options | 1u<<3));
	TRY(bmiWriteReg(SOC_CPU_CLOCK, 0));

	// The stub arguments are overwritten by the main firmware so the order is important.
	info->step = 3;
	TRY(bmiWriteMem(fw->parts[FW_STUB_ARGS].addr, data[FW_STUB_ARGS], fw->parts[FW_STUB_ARGS].size));
	TRY(bmiWriteMem(fw->parts[FW_STUB].addr, data[FW_STUB], fw->parts[FW_STUB].size));
	info->step = 4;
	TRY(bmiExecute(fw->parts[FW_STUB].addr + STUB_EXEC_OFFSET, 0, &info->stubResult));
	info->step = 5;
	TRY(bmiWriteLz(fw->parts[FW_MAIN].addr, data[FW_MAIN], fw->parts[FW_MAIN].size));
	info->step = 6;
	TRY(bmiWriteMem(fw->parts[FW_DATA].addr, data[FW_DATA], fw->parts[FW_DATA].size));
	TRY(bmiWriteMem32(AR6K_HOST_INTEREST + HI_DSET_LIST_HEAD, fw->parts[FW_DATA].addr));

	info->step = 7;
	TRY(bmiWriteMem32(AR6K_HOST_INTEREST + HI_MBOX_IO_BLOCK_SIZE, AR6K_BLOCK_SIZE));

	info->step = 8;
	const u32 cmd = BMI_DONE;
	TRY(bmiCmd(&cmd, 1, NULL, 0));

	// The stub already sets this so it doesn't tell if the firmware runs.
	info->step = 9;
	u32 ready = 0;
	for(u32 tries = 2000; tries > 0; tries--)
	{
		TRY(AR6K_diagRead32(AR6K_HOST_INTEREST + HI_BOARD_DATA_INITED, &ready));
		if(ready != 0) break;

		TIMER_sleepMs(1);
	}
	if(ready == 0) return AR6K_ERR_TIMEOUT;

	info->step = 10;
	TRY(AR6K_diagRead32(AR6K_HOST_INTEREST + HI_BOARD_DATA, &info->boardData));
	TRY(AR6K_diagRead32(info->boardData + BOARD_VERSION, &info->boardVersion));
	return (info->boardVersion>>24 == 0x60 ? 0 : AR6K_ERR_BOARD);
}

u32 AR6K_bootFirmware(const char *const path, Ar6kBootInfo *const info)
{
	*info = (Ar6kBootInfo){0};

	FwFile *const fw = loadFw(path);
	if(fw == NULL) return AR6K_ERR_FW_FILE;

	const u32 res = uploadAndStart(fw, info);
	free(fw);

	return res;
}
