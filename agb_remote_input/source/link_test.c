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

#ifdef LINK_TEST
#include "types.h"
#include "svc.h"
#include "mem_map.h"
#include "link_test.h"
#include "link_test_proto.h"

#define REG_LGY_PADCNT   (*(const vu16 *)(IO_COMMON_BASE + 0x4110A)) // Mirror of the GBA's KEYCNT.
#define REG_LGY_PAD_SEL  (*(vu16 *)(IO_COMMON_BASE + 0x41110))       // Which buttons to override.
#define REG_LGY_PAD_VAL  (*(vu16 *)(IO_COMMON_BASE + 0x41112))       // 0 = pressed.

#define THREAD_PRIORITY  (0x3F)
#define CORE_DEFAULT     (-2)
#define CORE1_FRAMES     (30u)     // Time for the thread on core 1 to show that it runs.
#define POLL_TICKS       (3 * TICKS_PER_MS)
#define YIELD_NS         (200000ll)

static alignas(8) u8 g_stacks[2][0x400];
static LtArm11 g_link;
static vu32 g_alive[2];
static vu32 g_stopCore1 = 0;
static vu32 g_wifi[LT_WIFI_WORDS];

static void pollThread(void *arg)
{
    const u32 index = (u32)arg; // 0: On core 1, 1: On the default core together with everything else.
    u32 last = (u32)svcGetSystemTick();
    while(true)
    {
        g_alive[index] = 1;
        if(index == 0 && g_stopCore1 != 0) svcExitThread();

        const u32 now = (u32)svcGetSystemTick();
        if(index != 0 && now - last >= POLL_TICKS)
        {
            // The Wi-Fi thread has the same priority, so it only runs if we let it.
            svcSleepThread(YIELD_NS);
            last = (u32)svcGetSystemTick();
        }

        // Avoid the system call above for most of the reads.
        for(u32 i = 0; i < 256; i++)
        {
            // The other side can write while we read. Only use values that are stable.
            const u32 keycnt = REG_LGY_PADCNT;
            if(REG_LGY_PADCNT != keycnt) continue;

            if(g_link.state <= LT_ST_CMD)
            {
                g_link.stats.core = index == 0;
                for(u32 j = 0; j < LT_WIFI_WORDS; j++) g_link.stats.wifi[j] = g_wifi[j];
            }
            const u16 val = ~ltArm11Step(&g_link, keycnt, now >> 23) & LT_MASK; // Changes every ~31 ms.

            // AgbBg writes both registers once per frame.
            if((REG_LGY_PAD_VAL & LT_MASK) != val) REG_LGY_PAD_VAL = val;
            if((REG_LGY_PAD_SEL & LT_MASK) != LT_MASK) REG_LGY_PAD_SEL = LT_MASK;
        }
    }
}

static s32 startThread(u32 index, s32 core)
{
    u32 handle = 0;
    return svcCreateThread(&handle, pollThread, (void *)index, g_stacks[index] + sizeof(g_stacks[index]), THREAD_PRIORITY, core);
}

void linkTestFrame(void)
{
    static u32 frame = 0;
    if(frame > CORE1_FRAMES) return;

    if(frame == 0 && startThread(0, 1) < 0) frame = CORE1_FRAMES; // Not allowed.
    if(frame == CORE1_FRAMES && g_alive[0] == 0)
    {
        g_stopCore1 = 1;
        startThread(1, CORE_DEFAULT);
    }
    frame++;
}

void linkTestSetWifi(const DsrShared *s)
{
    if(s == NULL)
    {
        g_wifi[LT_WIFI_ERROR] = 0xFFFF;
        return;
    }

    g_wifi[LT_WIFI_CONNECTED]  = s->connected;
    g_wifi[LT_WIFI_RUNS]      += 1;
    g_wifi[LT_WIFI_TRIES]      = s->numTries;
    g_wifi[LT_WIFI_STEP]       = s->step;
    g_wifi[LT_WIFI_BOOT_STEP]  = s->bootStep;
    g_wifi[LT_WIFI_ERROR]      = s->error;
    g_wifi[LT_WIFI_ERROR_STEP] = s->errorStep;
    g_wifi[LT_WIFI_BAD_CMD]    = s->badCmd;
    g_wifi[LT_WIFI_BAD_STATUS] = s->badStatus;
    g_wifi[LT_WIFI_CHIP_ID]    = s->chipId;
    g_wifi[LT_WIFI_REASON]     = s->disconnectReason;
}
#endif
