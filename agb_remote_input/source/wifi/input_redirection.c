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

#include "types.h"
#include "arm11/wifi/input_redirection.h"


// Apps send their state every 50 ms even if nothing changed.
#define TIMEOUT_MS  (500u)

// HOME/power buttons (1 = pressed).
#define SPECIAL_HOME        (1u<<0)
#define SPECIAL_POWER       (1u<<1)
#define SPECIAL_POWER_HELD  (1u<<2)


static u16 g_pressed = 0;
static u32 g_timeLeft = 0;
static u8 g_special = 0;
static bool g_homePressed = false;
static bool g_powerPressed = false;



void inputRedirectionHandle(const u8 *const data, const u32 size)
{
	// Buttons (0 = pressed), touch screen, circle pad and optionally New 3DS and HOME/power buttons (4 each).
	// The first 10 buttons have the same order as on the GBA. Everything else is not used.
	if(size < 12) return;

	g_pressed  = ~((u32)data[1]<<8 | data[0]) & 0x3FFu;
	g_timeLeft = TIMEOUT_MS;

	// The state is repeated while a button is held but we only want to know when it was pressed.
	// Remember it because the release may arrive before anyone looks at it.
	const u8 special = (size >= 20 ? data[16] : 0);
	const u8 down    = special & ~g_special;
	g_special = special;
	if((down & SPECIAL_HOME) != 0) g_homePressed = true;
	if((down & (SPECIAL_POWER | SPECIAL_POWER_HELD)) != 0) g_powerPressed = true;
}

void inputRedirectionTick(const u32 ms)
{
	if(g_timeLeft > ms) g_timeLeft -= ms;
	else inputRedirectionReset();
}

u16 inputRedirectionGetPressed(void)
{
	return g_pressed;
}

bool inputRedirectionHomePressed(void)
{
	const bool pressed = g_homePressed;
	g_homePressed = false;

	return pressed;
}

bool inputRedirectionPowerPressed(void)
{
	const bool pressed = g_powerPressed;
	g_powerPressed = false;

	return pressed;
}

void inputRedirectionReset(void)
{
	g_pressed      = 0;
	g_timeLeft     = 0;
	g_special      = 0;
	g_homePressed  = false;
	g_powerPressed = false;
}
