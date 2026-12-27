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

#include <3ds.h>
#include "menus/ds_wifi.h"
#include "ds_wifi_options.h"
#include "menu.h"
#include "draw.h"
#include "ifile.h"

#define COLOR_GRAY RGB565(0x0F, 0x1F, 0x0F)

static const char *const optionNames[DSW_OPT_COUNT] = {"Modern Wi-Fi", "Remote input"};

static FS_Path optionsPath(void)
{
    return fsMakePath(PATH_ASCII, DSW_OPTIONS_FILE);
}

// The saved options, 0 without the file.
static u32 readOptions(void)
{
    IFile file;
    if(R_FAILED(IFile_Open(&file, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""), optionsPath(), FS_OPEN_READ)))
        return 0;

    char text[DSW_OPTIONS_MAX_SIZE];
    u64 total = 0;
    const Result res = IFile_Read(&file, &total, text, sizeof(text));
    IFile_Close(&file);
    return R_SUCCEEDED(res) ? dswParseOptions(text, (u32)total) : 0;
}

static Result writeOptions(u32 options)
{
    char text[DSW_OPTIONS_TEXT_SIZE];
    const u32 size = dswFormatOptions(text, options);

    IFile file;
    Result res = IFile_Open(&file, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""), optionsPath(), FS_OPEN_CREATE | FS_OPEN_WRITE);
    if(R_SUCCEEDED(res))
    {
        u64 total = 0;
        res = IFile_SetSize(&file, 0);
        if(R_SUCCEEDED(res)) res = IFile_Write(&file, &total, text, size, FS_WRITE_FLUSH);
        IFile_Close(&file);
    }
    return res;
}

void RosalinaMenu_DsWifiOptions(void)
{
    const u32 loaded = readOptions();
    u32 options = loaded, selected = 0;
    Result saveRes = 0;

    Draw_Lock();
    Draw_ClearFramebuffer();
    Draw_FlushFramebuffer();
    Draw_Unlock();

    do
    {
        // Drawn over the last frame like Rosalina's own menus, without clearing it.
        Draw_Lock();
        Draw_DrawString(10, 10, COLOR_TITLE, "DS and GBA Wi-Fi options");
        u32 posY = 30;
        for(u32 i = 0; i < DSW_OPT_COUNT; i++)
        {
            const u32 option = 1u << i;
            const bool available = i == 0 || (options & (option >> 1)) != 0;
            Draw_DrawCharacter(10, posY, COLOR_TITLE, i == selected ? '>' : ' ');
            Draw_DrawFormattedString(30, posY, available ? COLOR_WHITE : COLOR_GRAY, "%-26s %-3s", optionNames[i],
                                     (options & option) ? "On" : "Off");
            posY += SPACING_Y;
        }
        posY += SPACING_Y;
        posY = Draw_DrawString(10, posY, COLOR_WHITE, "Remote input needs Modern Wi-Fi.\n"
                                                      "Changes apply to the next DS or GBA game.\n\n"
                                                      "Modern Wi-Fi also connects the link cable\nof Gen 3 Pokemon games over your network.\n\nA: change, B: save and go back");
        if(R_FAILED(saveRes))
            Draw_DrawFormattedString(10, posY + 2 * SPACING_Y, COLOR_RED, "Couldn't save to the SD card (0x%08lx).", saveRes);
        else
            Draw_DrawString(10, posY + 2 * SPACING_Y, COLOR_RED, "                                       ");
        Draw_FlushFramebuffer();
        Draw_Unlock();

        const u32 pressed = waitInputWithTimeout(1000);
        if(pressed & KEY_B)
        {
            // A second B leaves without saving.
            if(R_FAILED(saveRes)) return;
            saveRes = options == loaded ? 0 : writeOptions(options);
            if(R_SUCCEEDED(saveRes)) return;
        }
        else if(pressed & KEY_DOWN) selected = (selected + 1) % DSW_OPT_COUNT;
        else if(pressed & KEY_UP) selected = (selected + DSW_OPT_COUNT - 1) % DSW_OPT_COUNT;
        else if((pressed & KEY_A) && (selected == 0 || (options & (1u << (selected - 1))) != 0))
        {
            const u32 option = 1u << selected;
            options = dswSetOption(options, option, !(options & option));
            saveRes = 0;
        }
    }
    while(!menuShouldExit);

    // The menu was closed with its buttons.
    if(options != loaded) writeOptions(options);
}
