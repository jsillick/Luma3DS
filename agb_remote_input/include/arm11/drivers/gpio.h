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
#include "mem_map.h"

// Register offsets. Both registers only have this one bit and AgbBg doesn't use them.
typedef enum
{
    GPIO_WIFI_IFACE_SEL = 0x14,
    GPIO_ATHEROS_NRST   = 0x28
} Gpio;

ALWAYS_INLINE void GPIO_write(Gpio gpio, u8 val)
{
    vu16 *const reg = (vu16 *)(IO_COMMON_BASE + 0x47000 + gpio);
    *reg = (*reg & ~1u) | val;
}
