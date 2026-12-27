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
#include "game_link.h"
#include "link_test_proto.h"

#define REG_LGY_PADCNT   (*(const vu16 *)(IO_COMMON_BASE + 0x4110A)) // Mirror of the GBA's KEYCNT.
#define REG_LGY_PAD_SEL  (*(vu16 *)(IO_COMMON_BASE + 0x41110))       // Which buttons to override.
#define REG_LGY_PAD_VAL  (*(vu16 *)(IO_COMMON_BASE + 0x41112))       // 0 = pressed.

#define THREAD_PRIORITY  (0x3F)
#define CORE_DEFAULT     (-2)
#define CORE1_FRAMES     (30u)     // Time for the thread on core 1 to show that it runs.
#define WIFI_FRAME       (300u)    // Same as without this test.
#define SLICE_TICKS      (2 * TICKS_PER_MS)
#define YIELD_NS         (200000ll)

// One thread does everything. On core 1 it never has to sleep. The Wi-Fi code only gets time while the game doesn't use the link, except for a bit after
// each slice.

static alignas(8) u8 g_stack2[0x1000];
static LtArm11 g_link;
static vu32 g_frame = 0;
static vu32 g_alive = 0;
static vu32 g_giveUp = 0;          // The thread on core 1 must not start anymore.
static bool g_core1;
static vu32 g_wifi[LT_WIFI_WORDS];

void linkPoll(void)
{
    const u32 start = (u32)svcGetSystemTick();
    u32 now = start;
    do
    {
        // Avoid the system call for most of the reads.
        for(u32 i = 0; i < 64; i++)
        {
            // The other side can write while we read. Only use values that are stable.
            const u32 keycnt = REG_LGY_PADCNT;
            if(REG_LGY_PADCNT != keycnt) continue;

            if(g_link.state <= LT_ST_CMD)
            {
                g_link.stats.core = g_core1;
                for(u32 j = 0; j < LT_WIFI_WORDS; j++) g_link.stats.wifi[j] = g_wifi[j];
            }
            const u16 val = ~ltArm11Step(&g_link, keycnt, now >> 23) & LT_MASK; // Changes every ~31 ms.

            // AgbBg writes both registers once per frame.
            if((REG_LGY_PAD_VAL & LT_MASK) != val) REG_LGY_PAD_VAL = val;
            if((REG_LGY_PAD_SEL & LT_MASK) != LT_MASK) REG_LGY_PAD_SEL = LT_MASK;

            if(g_link.state == LT_ST_IDLE) break;
        }
        now = (u32)svcGetSystemTick();
    } while(g_link.state != LT_ST_IDLE && now - start < SLICE_TICKS);
}

void linkWait(s64 ns)
{
    const u32 ticks = (u32)((u32)ns / 1000 * TICKS_PER_MS / 1000);
    const u32 start = (u32)svcGetSystemTick();
    do
    {
        linkPoll();
        if(!g_core1) svcSleepThread(YIELD_NS); // The rest of AgbBg has a higher priority, but the kernel needs some time too.
    } while((u32)svcGetSystemTick() - start < ticks);
}

void linkTestSetStage(u32 stage)
{
    g_wifi[LT_WIFI_STAGE] = stage;
}

void linkThreadStart(void *arg)
{
    if(g_giveUp != 0 && arg != NULL) svcExitThread(); // Too late, the other one has replaced us.
    g_alive = 1;
    linkTestSetStage(LT_STAGE_RUNNING);
    while(g_frame < WIFI_FRAME) linkWait(1000000ll);
}

void linkFrame(void (*thread)(void *), void *stackTop)
{
    u32 handle = 0;
    if(g_frame == 0)
    {
        g_core1 = true;
        const s32 res = svcCreateThread(&handle, thread, (void *)1, stackTop, THREAD_PRIORITY, 1);
        g_wifi[LT_WIFI_THREAD] = (u32)res;
        if(res < 0) g_giveUp = 1;
    }
    else if(g_alive == 0 && (g_giveUp == 1 || g_frame == CORE1_FRAMES))
    {
        g_giveUp = 2;
        g_core1 = false;
        g_wifi[LT_WIFI_THREAD] = (u32)svcCreateThread(&handle, thread, NULL, g_stack2 + sizeof(g_stack2), THREAD_PRIORITY, CORE_DEFAULT);
        g_alive = 1; // Only once.
    }
    g_frame++;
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

u32 linkSendPacket(void *packet)
{
    (void)packet;
    return 0;
}

void linkReceivePacket(const void *packet, u32 size)
{
    (void)packet;
    (void)size;
}

void linkPatchGame(void) {}

bool linkIsPatched(void)
{
    return true; // Always starts the thread.
}
#endif
