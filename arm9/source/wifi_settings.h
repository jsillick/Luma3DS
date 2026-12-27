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
#include "twl_wifi/ds_wifi.h"
#include "twl_wifi/gba_wifi.h"

// Reads the networks with WPA or WPA2 that are saved on the console, from the flash chip of the Wi-Fi board. The unused ones
// at the end are empty. Returns their number.
u32 readWifiNetworks(DswNetwork networks[DSW_MAX_NETWORKS]);

// The start of the same chip. It has the settings for the radio of the DS. Zeros on errors. out must be aligned to 4 bytes.
void readWifiCalibration(u8 out[GBW_CALIBRATION_SIZE]);
