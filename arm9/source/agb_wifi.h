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
#include "3dsheaders.h"

// Adds the Wi-Fi code for GBA games (sd:/_nds/pokemon-modern-wifi-gba.bin from https://github.com/jsillick/pokemon-modern-wifi)
// to the decompressed AgbBg and updates the headers. code must point to the .code section inside of cxi.
// remoteInput: Other devices can press buttons in all games. Otherwise this only connects the link cable of known games.
// maxSize is the space available for the whole cxi. Returns the new size of the cxi or 0 if AgbBg wasn't changed: without
// the file, with one for another version of twl_wifi/gba_wifi.h or on errors. Games start normally then.
u32 addAgbWifi(Cxi *cxi, u8 *code, u32 codeSize, u32 maxSize, bool remoteInput);
