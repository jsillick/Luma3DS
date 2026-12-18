// SPDX-License-Identifier: GPL-3.0-or-later
// Raw 802.11 frames that carry remote input to a DS without an access point.
//
// The PC injects a data frame (FromDS, to broadcast) from a fixed, locally administered address. Its body is
// "DSRI", a version, flags, a sequence number and a normal Luma3DS InputRedirection packet (12 or 20 bytes).
// No hardware access so it can be tested on a PC.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define DSRI_HDR_SIZE      (24u)  // IEEE 802.11 data frame header.
#define DSRI_BODY_SIZE     (8u + 20u)
#define DSRI_FRAME_SIZE    (DSRI_HDR_SIZE + DSRI_BODY_SIZE)
#define DSRI_VERSION       (1u)

// Source address and BSSID of all input frames: 02:44:53:52:49:31 ("DSRI1", locally administered).
extern const uint8_t g_dsriAddr[6];

typedef struct
{
	uint16_t seq;
	uint8_t  flags;
	uint8_t  inputSize;   // 12 or 20.
	uint8_t  input[20];   // Luma3DS InputRedirection packet.
} DsriPacket;

// Frame types seen by a sniffer. For statistics only.
typedef enum
{
	DSRI_OTHER = 0,
	DSRI_BEACON,
	DSRI_DATA,
	DSRI_INPUT,
} DsriKind;

// Classifies a received frame (IEEE header + body) and fills *out for DSRI_INPUT.
DsriKind dsriParse(const uint8_t *frame, uint32_t size, DsriPacket *out);

// Number of frames missed between two sequence numbers (wraps at 16 bits).
uint32_t dsriLost(uint16_t last, uint16_t now);

// Luma3DS InputRedirection packet -> DS buttons (bits 0-11 like REG_KEYINPUT, 1 = pressed) and touch.
// The circle pad counts as the D-pad. touch: bits 0-11 X, 12-23 Y (0-0xFFF), bit 24 touched; 0 if not touched.
void dsriDecodeInput(const uint8_t *input, uint32_t size, uint16_t *buttons, uint32_t *touch);
