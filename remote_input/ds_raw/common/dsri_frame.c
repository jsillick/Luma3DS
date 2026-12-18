// SPDX-License-Identifier: GPL-3.0-or-later
#include <string.h>
#include "dsri_frame.h"

const uint8_t g_dsriAddr[6] = {0x02, 0x44, 0x53, 0x52, 0x49, 0x31};

#define CPAD_CENTER     (0x800)
#define CPAD_DEAD_ZONE  (400)
#define DPAD_RIGHT      (1u<<4)
#define DPAD_LEFT       (1u<<5)
#define DPAD_UP         (1u<<6)
#define DPAD_DOWN       (1u<<7)

DsriKind dsriParse(const uint8_t *frame, uint32_t size, DsriPacket *out)
{
	if(size < DSRI_HDR_SIZE) return DSRI_OTHER;

	const uint8_t fc0 = frame[0];
	const uint8_t type = fc0>>2 & 3u;
	if(type == 0 && (fc0>>4) == 8) return DSRI_BEACON;
	if(type != 2) return DSRI_OTHER;

	// From our address (addr2) with the magic in the body. Ignore subtype and DS bits so it also works if a
	// driver changes them.
	if(memcmp(frame + 10, g_dsriAddr, 6) != 0 || size < DSRI_HDR_SIZE + 8u + 12u) return DSRI_DATA;
	const uint8_t *body = frame + DSRI_HDR_SIZE;
	if(memcmp(body, "DSRI", 4) != 0 || body[4] != DSRI_VERSION) return DSRI_DATA;

	uint32_t inputSize = size - DSRI_HDR_SIZE - 8u;
	inputSize = (inputSize >= 20u ? 20u : 12u);
	if(out != NULL)
	{
		out->flags = body[5];
		out->seq = (uint16_t)(body[6] | body[7]<<8);
		out->inputSize = (uint8_t)inputSize;
		memset(out->input, 0, sizeof(out->input));
		memcpy(out->input, body + 8, inputSize);
	}

	return DSRI_INPUT;
}

uint32_t dsriLost(uint16_t last, uint16_t now)
{
	const uint16_t diff = (uint16_t)(now - last);
	// Old or repeated frames (the PC sends each one more than once) aren't losses.
	if(diff == 0 || diff >= 0x8000u) return 0;
	return diff - 1u;
}

void dsriDecodeInput(const uint8_t *input, uint32_t size, uint16_t *buttons, uint32_t *touch)
{
	*buttons = 0;
	*touch = 0;
	if(size < 12) return;

	uint16_t pressed = (uint16_t)(~((uint32_t)input[1]<<8 | input[0]) & 0xFFFu);

	const uint32_t cpad = (uint32_t)input[10]<<16 | (uint32_t)input[9]<<8 | input[8];
	const int32_t x = (int32_t)(cpad & 0xFFFu) - CPAD_CENTER;
	const int32_t y = (int32_t)(cpad>>12 & 0xFFFu) - CPAD_CENTER;
	if(x * x + y * y >= CPAD_DEAD_ZONE * CPAD_DEAD_ZONE)
	{
		// 5/12 is about tan(22.5 degrees), so all 8 directions are equally large.
		const int32_t absX = (x < 0 ? -x : x);
		const int32_t absY = (y < 0 ? -y : y);
		if(absX * 12 > absY * 5) pressed |= (x < 0 ? DPAD_LEFT : DPAD_RIGHT);
		if(absY * 12 > absX * 5) pressed |= (y < 0 ? DPAD_DOWN : DPAD_UP);
	}
	*buttons = pressed;

	const uint32_t t = (uint32_t)input[7]<<24 | (uint32_t)input[6]<<16 | (uint32_t)input[5]<<8 | input[4];
	if(t & (1u<<24)) *touch = t & 0x1FFFFFFu;
}
