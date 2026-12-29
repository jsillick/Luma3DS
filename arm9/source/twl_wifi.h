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

// The options that Rosalina or TWiLight Menu++ saved, 0 without the file. See twl_wifi/ds_wifi_options.h
u32 readWifiOptions(void);

// Adds the Wi-Fi core for DS games (sd:/_nds/pokemon-modern-wifi-3ds.bin from https://github.com/jsillick/pokemon-modern-wifi) to the DS
// launcher inside of the decompressed TwlBg, for Nintendo WFC over WPA or WPA2, when Modern Wi-Fi is on in
// sd:/_nds/wifi_options.ini (see twl_wifi/ds_wifi_options.h). Nothing happens without the files. The game
// starts normally if the launcher is another version.
void addTwlWifi(u8 *code, u32 codeSize);
