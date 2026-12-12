/*
 *   This file is part of open_agb_firm
 *   Copyright (C) 2026 open_agb_firm contributors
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
 */

#include <string.h>
#include "types.h"
#include "arm11/wifi/wifi_config.h"



static bool isSpace(const char c)
{
	return c == ' ' || c == '\t' || c == '\r';
}

static void trim(const char **const start, const char **const end)
{
	while(*start < *end && isSpace(**start)) (*start)++;
	while(*end > *start && isSpace((*end)[-1])) (*end)--;
}

static void copyValue(char *const out, const u32 outSize, const char *const start, const char *const end)
{
	// Too long values are treated as missing.
	const u32 size = end - start;
	memset(out, 0, outSize);
	if(size < outSize) memcpy(out, start, size);
}

// The normal INI parser is not used because it cuts off values at some characters that are valid in passwords.
bool wifiParseConfig(const char *text, WifiConfig *const config)
{
	memset(config, 0, sizeof(WifiConfig));
	if(strncmp(text, "\xEF\xBB\xBF", 3) == 0) text += 3; // Byte order mark.

	while(*text != '\0')
	{
		const char *lineEnd = strchr(text, '\n');
		if(lineEnd == NULL) lineEnd = text + strlen(text);

		const char *const separator = memchr(text, '=', lineEnd - text);
		if(separator != NULL)
		{
			const char *name = text, *nameEnd = separator;
			const char *value = separator + 1, *valueEnd = lineEnd;
			trim(&name, &nameEnd);
			trim(&value, &valueEnd);

			const u32 nameSize = nameEnd - name;
			if(nameSize == 4 && memcmp(name, "ssid", 4) == 0)
				copyValue(config->ssid, sizeof(config->ssid), value, valueEnd);
			else if(nameSize == 8 && memcmp(name, "password", 8) == 0)
				copyValue(config->password, sizeof(config->password), value, valueEnd);
		}

		text = (*lineEnd == '\0' ? lineEnd : lineEnd + 1);
	}

	return config->ssid[0] != '\0' && strlen(config->password) >= 8;
}
