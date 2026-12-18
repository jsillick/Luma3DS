// SPDX-License-Identifier: Zlib
// The default BlocksDS ARM7 core with DSWiFi, plus one change: after the ARM9 asks for it, the RX filter of the
// DS WiFi hardware accepts every frame. DSWiFi only opens it for some frame types and drops data frames from
// other networks, which is what our input frames are.

#include <nds.h>
#include <dswifi7.h>

#define FIFO_DSRI      FIFO_USER_01
#define W_RXFILTER     (*(vu16*)0x048080D0)
#define W_RXFILTER2    (*(vu16*)0x048080E0)

static volatile bool exit_loop = false;
// 0: DSWiFi decides, 1: accept everything, 2: only data frames sent from an access point (like ours).
static volatile u32 filter_mode = 0;

static void power_button_callback(void)
{
    exit_loop = true;
}

static void dsri_handler(u32 value, void *userdata)
{
    (void)userdata;
    filter_mode = value;
}

static void vblank_handler(void)
{
    inputGetAndSend();

    // DSWiFi only writes the filter when its mode changes. Repeat it so we win after any change.
    if (filter_mode == 1)
    {
        W_RXFILTER  = 0x0FFF; // Everything except bit 12, which changes how the RX buffer is updated.
        W_RXFILTER2 = 0;      // Don't ignore any combination of the FromDS/ToDS bits.
    }
    else if (filter_mode == 2)
    {
        W_RXFILTER  = BIT(11) | 0x7E; // Data frames of other networks, data subtypes.
        W_RXFILTER2 = BIT(0) | BIT(1) | BIT(3); // Only FromDS/ToSTA, which is what our frames are.
    }
}

int main(void)
{
    enableSound();
    readUserSettings();
    ledBlink(0);
    touchInit();

    irqInit();
    fifoInit();

    installWifiFIFO();
    installSoundFIFO();
    installSystemFIFO();

    fifoSetValue32Handler(FIFO_DSRI, dsri_handler, NULL);
    setPowerButtonCB(power_button_callback);
    initClockIRQTimer(LIBNDS_DEFAULT_TIMER_RTC);

    irqSet(IRQ_VBLANK, vblank_handler);
    irqEnable(IRQ_VBLANK);

    while (!exit_loop)
    {
        const uint16_t key_mask = KEY_SELECT | KEY_START | KEY_L | KEY_R;
        uint16_t keys_pressed = ~REG_KEYINPUT;

        if ((keys_pressed & key_mask) == key_mask)
            exit_loop = true;

        cothread_yield_irq(IRQ_VBLANK);
    }

    return 0;
}
