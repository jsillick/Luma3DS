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

// Adds our program for DS games (remote_input/) to the DS launcher inside of the decompressed TwlBg. The game starts normally
// if the launcher is another version or if the firmware of the Wi-Fi chip can't be read.
// inputRedirection: InputRedirection was running in Rosalina when the game was launched. modernWifi: Nintendo WFC over
// the Wi-Fi chip of the 3DS (Rosalina's miscellaneous options), always included in the first one. Nothing is added if
// both are off.
void addTwlRemoteInput(u8 *code, u32 codeSize, bool inputRedirection, bool modernWifi);
