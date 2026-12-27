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
#include "remote_input_arm11.h"

// Only in builds with LINK_TEST=1. See link_test/README.md. Don't start other GBA games with such a build.

void linkTestFrame(void (*thread)(void *), void *stackTop); // Once per frame. Starts the thread on the first call.
void linkTestThreadStart(void);         // The thread must call this first.
void linkTestPoll(void);                // The thread must call this all the time. Returns after a short time.
void linkTestWait(s64 ns);              // Same but for this time.
void linkTestSetStage(u32 stage);
void linkTestSetWifi(const DsrShared *s); // NULL: The Wi-Fi code is not valid.
