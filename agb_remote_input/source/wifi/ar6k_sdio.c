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

// Register layout and init order are based on DSiWifi by Max Thomas (MIT)
// and the WiFi/SDIO stubs in libn3ds by profi200 (GPLv3).

#include "types.h"
#include "arm11/wifi/ar6k_sdio.h"
#include "arm11/drivers/cfg11.h"
#include "arm11/drivers/gpio.h"
#include "arm11/drivers/mcu.h"
#include "arm11/drivers/timer.h"
#include "drivers/tmio.h"


#define INIT_CLOCK     (400000u)
#define DEFAULT_CLOCK  (25000000u)

#define CMD0_GO_IDLE_STATE       (CMD_RESP_NONE | 0u)
#define CMD3_SEND_RELATIVE_ADDR  (CMD_RESP_R6   | 3u)
#define CMD5_IO_SEND_OP_COND     (CMD_RESP_R4   | 5u)
#define CMD7_SELECT_CARD         (CMD_RESP_R1b  | 7u)
#define CMD52_IO_RW_DIRECT       (CMD_RESP_R5   | 52u)
#define CMD53_IO_READ_EXTENDED   (CMD_SEC_SDIO | CMD_DATA_R | CMD_DATA_EN | CMD_RESP_R5 | 53u)

// CMD5.
#define OCR_READY     (1u<<31)
#define OCR_3_2_3_3V  (1u<<20)

// CMD52/53.
#define ARG_WRITE     (1u<<31)
#define ARG_FUNC(f)   ((u32)(f)<<28)
#define ARG_INC_ADDR  (1u<<26)
#define ARG_ADDR(a)   (((a) & 0x1FFFFu)<<9)
// Error, invalid function, out of range. Bits 14-15 are about the previous command so ignore them.
#define R5_ERRORS     (1u<<11 | 1u<<9 | 1u<<8)

// Function 0 registers (CCCR).
#define CCCR_IO_ENABLE      (0x02u)
#define CCCR_IO_READY       (0x03u)
#define CCCR_BUS_CONTROL    (0x07u)
#define CCCR_FUNC0_BLKSIZE  (0x10u)
#define CCCR_FUNC1_BLKSIZE  (0x110u)

#define BUS_CONTROL_CD_DISABLE  (1u<<7) // Disconnect the DAT3 pull-up.
#define BUS_CONTROL_4BIT        (2u)

// Function 1 registers.
#define REG_WINDOW_DATA       (0x474u)
#define REG_WINDOW_WRITE_ADDR (0x478u)
#define REG_WINDOW_READ_ADDR  (0x47Cu)


static TmioPort g_port = {0};



void AR6K_powerOn(void)
{
	getCfg11Regs()->wifi_power = WIFI_POWER_ON;
	GPIO_write(GPIO_WIFI_IFACE_SEL, 0); // Select the Atheros chip instead of DS WiFi.

	// Always go through a reset to get a known state.
	GPIO_write(GPIO_ATHEROS_NRST, 0);
	TIMER_sleepMs(10);
	GPIO_write(GPIO_ATHEROS_NRST, 1);
	TIMER_sleepMs(10); // Needs at least ~2 ms.

	MCU_setWifiLedState(1);

	// On ARM11 this only touches controller 2.
	TMIO_init();
}

void AR6K_powerOff(void)
{
	TMIO_deinit();

	MCU_setWifiLedState(0);
	GPIO_write(GPIO_ATHEROS_NRST, 0);
	getCfg11Regs()->wifi_power = 0;
}

u32 AR6K_sdioInit(u32 *const ocrOut)
{
	TmioPort *const port = &g_port;
	TMIO_initPort(port, 0);
	TMIO_setBuffer(port, NULL, 0);
	TMIO_powerupSequence(port);

	u32 res = TMIO_sendCommand(port, CMD0_GO_IDLE_STATE, 0);
	if(res != 0) return res;

	u32 ocr;
	u32 tries = 200;
	while(1)
	{
		res = TMIO_sendCommand(port, CMD5_IO_SEND_OP_COND, OCR_3_2_3_3V);
		if(res != 0) return res;

		ocr = port->resp[0];
		if(ocr & OCR_READY) break;
		if(--tries == 0) return AR6K_ERR_TIMEOUT;

		TIMER_sleepMs(5);
	}
	if(ocrOut != NULL) *ocrOut = ocr;
	if((ocr & OCR_3_2_3_3V) == 0) return AR6K_ERR_VOLTAGE;

	TMIO_setClock(port, INIT_CLOCK);

	res = TMIO_sendCommand(port, CMD3_SEND_RELATIVE_ADDR, 0);
	if(res != 0) return res;

	res = TMIO_sendCommand(port, CMD7_SELECT_CARD, port->resp[0] & 0xFFFF0000u);
	if(res != 0) return res;

	TMIO_setClock(port, DEFAULT_CLOCK);

	return 0;
}

static u32 setBlockSize(const u32 reg)
{
	const u32 res = AR6K_write8(0, reg, AR6K_BLOCK_SIZE & 0xFFu);
	return (res != 0 ? res : AR6K_write8(0, reg + 1, AR6K_BLOCK_SIZE>>8));
}

u32 AR6K_sdioSetupBus(void)
{
	u8 busControl;
	u32 res = AR6K_read8(0, CCCR_BUS_CONTROL, &busControl);
	if(res != 0) return res;

	res = AR6K_write8(0, CCCR_BUS_CONTROL, busControl | BUS_CONTROL_CD_DISABLE | BUS_CONTROL_4BIT);
	if(res != 0) return res;
	TMIO_setBusWidth(&g_port, 4);

	res = setBlockSize(CCCR_FUNC0_BLKSIZE);
	return (res != 0 ? res : setBlockSize(CCCR_FUNC1_BLKSIZE));
}

u32 AR6K_sdioEnableFunc1(void)
{
	u32 res = AR6K_write8(0, CCCR_IO_ENABLE, 1u<<1);
	if(res != 0) return res;

	for(u32 tries = 100; tries > 0; tries--)
	{
		u8 ready;
		res = AR6K_read8(0, CCCR_IO_READY, &ready);
		if(res != 0) return res;
		if(ready & 1u<<1) return 0;

		TIMER_sleepMs(1);
	}

	return AR6K_ERR_TIMEOUT;
}

u32 AR6K_read8(const u8 func, const u32 addr, u8 *const out)
{
	TMIO_setBuffer(&g_port, NULL, 0);
	const u32 res = TMIO_sendCommand(&g_port, CMD52_IO_RW_DIRECT, ARG_FUNC(func) | ARG_ADDR(addr));
	if(res != 0) return res;

	const u32 resp = g_port.resp[0];
	*out = resp & 0xFFu;

	return (resp & R5_ERRORS ? AR6K_ERR_R5 : 0);
}

u32 AR6K_write8(const u8 func, const u32 addr, const u8 val)
{
	TMIO_setBuffer(&g_port, NULL, 0);
	const u32 res = TMIO_sendCommand(&g_port, CMD52_IO_RW_DIRECT, ARG_WRITE | ARG_FUNC(func) | ARG_ADDR(addr) | val);
	if(res != 0) return res;

	return (g_port.resp[0] & R5_ERRORS ? AR6K_ERR_R5 : 0);
}

u32 AR6K_readBlock(const u8 func, const u32 addr, void *const buf)
{
	TMIO_setBlockLen(&g_port, AR6K_BLOCK_SIZE);
	TMIO_setBuffer(&g_port, buf, 1);
	const u32 res = TMIO_sendCommand(&g_port, CMD53_IO_READ_EXTENDED,
	                                 ARG_FUNC(func) | ARG_INC_ADDR | ARG_ADDR(addr) | AR6K_BLOCK_SIZE);
	if(res != 0) return res;

	return (g_port.resp[0] & R5_ERRORS ? AR6K_ERR_R5 : 0);
}

u32 AR6K_readReg32(const u32 addr, u32 *const out)
{
	u32 val = 0;
	for(u32 i = 0; i < 4; i++)
	{
		u8 tmp;
		const u32 res = AR6K_read8(1, addr + i, &tmp);
		if(res != 0) return res;
		val |= (u32)tmp<<(8 * i);
	}
	*out = val;

	return 0;
}

// The access is triggered by writing the least significant byte so it must be last.
static u32 setWindowAddr(const u32 reg, const u32 addr)
{
	for(u32 i = 4; i-- > 0;)
	{
		const u32 res = AR6K_write8(1, reg + i, addr>>(8 * i));
		if(res != 0) return res;
	}

	return 0;
}

u32 AR6K_diagRead32(const u32 addr, u32 *const out)
{
	const u32 res = setWindowAddr(REG_WINDOW_READ_ADDR, addr);
	return (res != 0 ? res : AR6K_readReg32(REG_WINDOW_DATA, out));
}

u32 AR6K_diagWrite32(const u32 addr, const u32 val)
{
	for(u32 i = 0; i < 4; i++)
	{
		const u32 res = AR6K_write8(1, REG_WINDOW_DATA + i, val>>(8 * i));
		if(res != 0) return res;
	}

	return setWindowAddr(REG_WINDOW_WRITE_ADDR, addr);
}
