// SPDX-License-Identifier: GPL-3.0-or-later
// DS raw input test. Listens for input frames from a PC (see pc/ds_raw_input.py) with the DS WiFi hardware and
// shows what arrives. Runs on DS, DS Lite, and DSi/3DS (always with the DS-compatible WiFi).
//
// Controls: L/R change the channel, X switches the RX filter, SELECT clears the counters, START exits.

#include <stdio.h>
#include <string.h>
#include <nds.h>
#include <dswifi9.h>

#include "dsri_frame.h"

#define FIFO_DSRI  FIFO_USER_01

// Written by the packet handler, which runs in an interrupt.
static volatile u32 g_frames, g_beacons, g_data, g_inputs, g_lost, g_dups;
static volatile u16 g_lastSeq;
static volatile bool g_haveSeq;
static volatile u16 g_buttons;
static volatile u32 g_touch;
static volatile u32 g_lastInputFrame;
static volatile u8  g_lastOther[6];
static volatile u32 g_vblanks;

static void packetHandler(int address, int length)
{
    u8 buf[DSRI_FRAME_SIZE];
    const u32 size = (u32)length < sizeof(buf) ? (u32)length : sizeof(buf);
    Wifi_RxRawReadPacket(address, size, buf);
    g_frames++;

    DsriPacket pkt;
    switch (dsriParse(buf, size, &pkt))
    {
        case DSRI_BEACON:
            g_beacons++;
            for (int i = 0; i < 6; i++) g_lastOther[i] = buf[10 + i];
            break;
        case DSRI_DATA:
            g_data++;
            for (int i = 0; i < 6; i++) g_lastOther[i] = buf[10 + i];
            break;
        case DSRI_INPUT:
        {
            // The PC repeats frames because nobody acknowledges them, and keep-alives reuse the sequence number
            // of the last change. They still count as a sign of life and may carry a slightly newer state.
            if (g_haveSeq && pkt.seq == g_lastSeq)
            {
                g_dups++;
            }
            else
            {
                if (g_haveSeq) g_lost += dsriLost(g_lastSeq, pkt.seq);
                g_lastSeq = pkt.seq;
                g_haveSeq = true;
                g_inputs++;
            }

            u16 buttons;
            u32 touch;
            dsriDecodeInput(pkt.input, pkt.inputSize, &buttons, &touch);
            g_buttons = buttons;
            g_touch = touch;
            g_lastInputFrame = g_vblanks;
            break;
        }
        default:
            break;
    }
}

static const char *const g_names[12] = {"A", "B", "SEL", "STA", "RGT", "LFT", "UP", "DWN", "R", "L", "X", "Y"};

static PrintConsole g_top, g_bottom;

int main(int argc, char **argv)
{
    (void)argc; (void)argv;

    videoSetMode(MODE_0_2D);
    videoSetModeSub(MODE_0_2D);
    vramSetBankA(VRAM_A_MAIN_BG);
    vramSetBankC(VRAM_C_SUB_BG);
    consoleInit(&g_top, 0, BgType_Text4bpp, BgSize_T_256x256, 31, 0, true, true);
    consoleInit(&g_bottom, 0, BgType_Text4bpp, BgSize_T_256x256, 31, 0, false, true);

    consoleSelect(&g_top);
    printf("DS raw input test\n\nStarting WiFi (DS mode)...\n");

    // DS-compatible WiFi even on DSi/3DS, no access point, no IP stack.
    if (!Wifi_InitDefault(INIT_ONLY | WIFI_LOCAL_ONLY | WIFI_DS_MODE_ONLY))
    {
        printf("Wifi_InitDefault failed.\nPress START to exit.\n");
        while (1)
        {
            swiWaitForVBlank();
            scanKeys();
            if (keysDown() & KEY_START) return 0;
        }
        return 0;
    }

    int channel = 6;
    Wifi_RawSetPacketHandler(packetHandler);
    Wifi_EnableWifi();
    Wifi_SetPromiscuousMode(1);
    Wifi_SetChannel(channel);
    int filter = 2;
    fifoSendValue32(FIFO_DSRI, filter);

    u32 secStart = 0, secInputs = 0, secFrames = 0, secLost = 0;
    u32 rateInputs = 0, rateFrames = 0, rateLost = 0;

    u8 mac[6] = {0};
    Wifi_GetData(WIFIGETDATA_MACADDRESS, 6, mac);

    while (1)
    {
        swiWaitForVBlank();
        g_vblanks++;
        scanKeys();
        const u32 down = keysDown();
        if (down & KEY_START) break;
        if (down & (KEY_L | KEY_R))
        {
            channel += (down & KEY_R) ? 1 : -1;
            if (channel < 1) channel = 13;
            if (channel > 13) channel = 1;
            Wifi_SetChannel(channel);
        }
        if (down & KEY_X)
        {
            filter = (filter == 2) ? 1 : 2;
            fifoSendValue32(FIFO_DSRI, filter);
        }
        if (g_vblanks - secStart >= 60)
        {
            rateInputs = g_inputs - secInputs;
            rateFrames = g_frames - secFrames;
            rateLost = g_lost - secLost;
            secInputs = g_inputs;
            secFrames = g_frames;
            secLost = g_lost;
            secStart = g_vblanks;
        }
        if (down & KEY_SELECT)
        {
            g_frames = g_beacons = g_data = g_inputs = g_lost = g_dups = 0;
            g_haveSeq = false;
            secInputs = secFrames = secLost = 0;
        }

        const bool fresh = (g_vblanks - g_lastInputFrame) < 30; // Half a second.
        const u16 buttons = fresh ? g_buttons : 0;
        const u32 touch = fresh ? g_touch : 0;

        consoleSelect(&g_top);
        consoleClear();
        printf("DS raw input test\n");
        printf("My MAC %02X:%02X:%02X:%02X:%02X:%02X\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        printf("Channel %2d  (L/R to change)\n", channel);
        printf("Filter  %s  (X)\n\n", filter == 2 ? "data only" : "everything");
        printf("All frames   %lu\n", (unsigned long)g_frames);
        printf("Beacons      %lu\n", (unsigned long)g_beacons);
        printf("Other data   %lu\n", (unsigned long)g_data);
        printf("Last other   %02X:%02X:%02X:%02X:%02X:%02X\n\n", g_lastOther[0], g_lastOther[1], g_lastOther[2],
               g_lastOther[3], g_lastOther[4], g_lastOther[5]);
        printf("Input frames %lu\n", (unsigned long)g_inputs);
        printf("Repeats      %lu\n", (unsigned long)g_dups);
        printf("Lost         %lu\n", (unsigned long)g_lost);
        printf("Last seq     %u\n", (unsigned)g_lastSeq);
        printf("Status       %s\n", fresh ? "RECEIVING" : (g_inputs ? "timed out" : "waiting"));
        printf("Last second  %lu in, %lu lost\n", (unsigned long)rateInputs, (unsigned long)rateLost);
        printf("             %lu frames total\n", (unsigned long)rateFrames);
        if (g_inputs + g_lost)
            printf("Received     %lu%%\n", (unsigned long)(g_inputs * 100 / (g_inputs + g_lost)));
        printf("\n");
        printf("SELECT: reset  START: exit\n");

        consoleSelect(&g_bottom);
        consoleClear();
        printf("Remote buttons:\n\n");
        for (int i = 0; i < 12; i++)
            printf(" %-4s %s\n", g_names[i], (buttons & BIT(i)) ? "##" : "..");
        if (touch)
        {
            const u32 x = (touch & 0xFFF) * 256 / 4096;
            const u32 y = (touch >> 12 & 0xFFF) * 192 / 4096;
            printf("\nTouch %3lu, %3lu\n", (unsigned long)x, (unsigned long)y);
        }
        else
        {
            printf("\nTouch -\n");
        }
    }

    fifoSendValue32(FIFO_DSRI, 0);
    Wifi_DisableWifi();
    return 0;
}
