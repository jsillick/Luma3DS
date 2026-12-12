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

/*
    Remote input for GBA games in AGB_FIRM.

    This runs inside of AgbBg, the only process on the Arm11 side of AGB_FIRM. Luma's Arm9 code adds it to AgbBg
    and hooks the function that sets the GBA button override registers once per frame.
    Everything else happens in our own low priority thread.
*/

#include "types.h"
#include "svc.h"
#include "agb_bg.h"
#include "message.h"
#include "arm11/drivers/timer.h"
#include "arm11/wifi/ar6k_boot.h"
#include "arm11/wifi/input_redirection.h"
#include "arm11/wifi/wifi.h"

// The lowest. The default for threads in AgbBg is 0x30 and the kernel doesn't switch between threads with the same
// priority on its own, so we would block them while waiting for the hardware.
#define THREAD_PRIORITY  (0x3F)
#define THREAD_CORE      (-2)   // Default of the process.
#define UPDATE_MS        (5u)
#define RETRY_MS         (5000u)

// Don't slow down the start of the game.
#define THREAD_START_FRAME  (300u) // ~5 seconds.

static alignas(8) u8 threadStack[0x4000];

// Written by our thread and read by the hook. The hook resets the last 2.
static vu16 remotePressed = 0;
static vu8 remoteHome = 0;
static vu8 remotePower = 0;

static u32 getMs(void)
{
    return (u32)(svcGetSystemTick() / TICKS_PER_MS);
}

static u32 runConnection(void)
{
    u32 last = getMs();
    while(true)
    {
        TIMER_sleepMs(UPDATE_MS);

        const u32 now = getMs();

        // WiFi turns itself off and releases all buttons on errors.
        const u32 res = wifiUpdate(now - last);
        last = now;

        remotePressed = inputRedirectionGetPressed();
        if(inputRedirectionHomePressed()) remoteHome = 1;
        if(inputRedirectionPowerPressed()) remotePower = 1;
        if(res != 0) return res;
    }
}

static void showConnected(void)
{
    const u8 *ip = wifiGetIp();
    if(ip == NULL) return;

    char text[16];
    char *out = text;
    for(u32 i = 0; i < 4; i++)
    {
        const u32 num = ip[i];
        if(i != 0) *out++ = '.';
        if(num >= 100) *out++ = '0' + num / 100;
        if(num >= 10) *out++ = '0' + num / 10 % 10;
        *out++ = '0' + num % 10;
    }
    *out = '\0';

    messageShow("Wi-Fi connected", text);
}

static void showFailed(u32 res)
{
    const char *text;
    switch(res)
    {
        case WIFI_ERR_CONFIG:    text = "Check wifi.ini"; break;
        case WIFI_ERR_SECURITY:  text = "Needs WPA2 (AES)"; break;
        case AR6K_ERR_FW_FILE:   text = "Check wifi_fw.bin"; break;
        case WIFI_ERR_NOT_FOUND: text = "Network not found"; break;
        default:                 text = "Trying again...";
    }

    messageShow("Wi-Fi failed", text);
}

static void threadMain(void *arg)
{
    (void)arg;

    bool failed = false;
    while(wifiIsConfigured())
    {
        u32 res = wifiStart();
        if(res == 0)
        {
            failed = false;
            showConnected();
            res = runConnection();
        }
        else if(!failed)
        {
            // Only once and not for each new try.
            failed = true;
            showFailed(res);
        }

        // Trying again doesn't help with these.
        if(res == WIFI_ERR_CONFIG || res == WIFI_ERR_SECURITY || res == AR6K_ERR_FW_FILE) break;
        TIMER_sleepMs(RETRY_MS);
    }

    svcExitThread();
}

// Called once per frame by AgbBg just before it uses the pad state and events. Must return quickly.
// Returns the pressed buttons for the GBA.
u32 agbInputGetPressed(void)
{
    static u32 frame = 0, lastPressed = 0, blocked = 0;
    if(frame <= THREAD_START_FRAME && frame++ == THREAD_START_FRAME)
    {
        // On errors the game continues without us.
        u32 handle = 0;
        svcCreateThread(&handle, threadMain, NULL, threadStack + sizeof(threadStack), THREAD_PRIORITY, THREAD_CORE);
    }

    if(remoteHome != 0)
    {
        remoteHome = 0;
        g_agbBg.events[0].signaled = 1;
    }
    if(remotePower != 0)
    {
        remotePower = 0;
        g_agbBg.events[1].signaled = 1;
    }

    // AgbBg calculates all of these from the hardware registers every frame.
    const u32 pressed = remotePressed;
    g_agbBg.pad->held |= pressed;
    g_agbBg.pad->down |= pressed & ~lastPressed;
    g_agbBg.pad->up   |= lastPressed & ~pressed;
    lastPressed = pressed;

    // Buttons pressed in the dialog must not do anything in the game, even if they are still held when it closes.
    if(*g_agbBg.state == STATE_HOME_DIALOG) blocked = pressed;
    else blocked &= pressed;

    return pressed & ~blocked;
}
