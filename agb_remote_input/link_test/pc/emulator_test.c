// SPDX-License-Identifier: GPL-3.0-or-later
// Runs link_test.gba in mGBA with the code of the ARM11 connected to the button registers. See README.md.
// Usage: emulator_test link_test.gba <mode> [screenshot.ppm]

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mgba/core/core.h>
#include <mgba/core/config.h>
#include <mgba/core/log.h>
#include <mgba/internal/gba/gba.h>
#include <mgba/internal/gba/io.h>
#include "../../include/link_test_proto.h"

enum { MODE_GOOD, MODE_NO_KEYCNT, MODE_NEEDS_IRQ_BIT, MODE_NO_BUTTONS, MODE_WRONG_BITS, MODE_STOPS };
static const char *const g_modes[] = {"good", "no-keycnt", "needs-irq-bit", "no-buttons", "wrong-bits", "stops"};

static int g_mode;
static struct GBA *g_gba;
static LtArm11 g_link;
static uint32_t g_reads, g_frames;

// The answer arrives one read late, like from another processor.
static uint16_t readKeys(struct mKeyCallback *const cb)
{
	(void)cb;
	static uint16_t last;
	const uint16_t pressed = last;
	uint32_t keycnt = g_gba->memory.io[GBA_REG_KEYCNT>>1];
	g_reads++;
	if(g_mode == MODE_NO_KEYCNT) keycnt = 0;
	if(g_mode == MODE_NEEDS_IRQ_BIT && (keycnt & 0x4000) == 0) keycnt = 0;
	if(g_mode == MODE_WRONG_BITS && (g_reads % 100003) < 6 && g_frames > 200) keycnt ^= 4;
	if(!(g_mode == MODE_STOPS && g_link.stats.bytes >= 100000))
	{
		g_link.stats.wifi[LT_WIFI_CONNECTED] = g_frames > 1200;
		g_link.stats.wifi[LT_WIFI_RUNS] = g_frames;
		g_link.stats.core   = 1;
		last = ltArm11Step(&g_link, keycnt, g_frames / 2);
	}
	return g_mode == MODE_NO_BUTTONS ? 0 : pressed;
}

static void noLog(struct mLogger *l, int c, enum mLogLevel level, const char *f, va_list a)
{
	(void)l; (void)c; (void)level; (void)f; (void)a;
}

int main(int argc, char **argv)
{
	if(argc < 3) return 2;
	for(g_mode = 0; g_mode < 6 && strcmp(argv[2], g_modes[g_mode]) != 0; g_mode++);
	if(g_mode == 6) return 2;

	static struct mLogger logger = {.log = noLog};
	mLogSetDefaultLogger(&logger);
	struct mCore *const core = mCoreFind(argv[1]);
	if(core == NULL || !core->init(core)) return 2;
	mCoreInitConfig(core, NULL);
	static mColor video[240 * 160];
	core->setVideoBuffer(core, video, 240);
	if(!mCoreLoadFile(core, argv[1])) return 2;
	core->reset(core);

	g_gba = core->board;
	static struct mKeyCallback cb = {.readKeys = readKeys, .requireOpposingDirections = true};
	g_gba->keyCallback = &cb;

	char *text = NULL;
	for(g_frames = 0; g_frames < 60 * 120; g_frames++)
	{
		core->runFrame(core);
		if(g_frames % 60 != 0) continue;
		void *sram = NULL;
		const size_t size = core->savedataClone(core, &sram);
		if(size == 0) continue;
		free(text);
		text = sram;
		text[size - 1] = '\0';
		if(strstr(text, "Done.") != NULL) break;
	}
	printf("--- %s, %u frames\n%s", argv[2], g_frames, text != NULL ? text : "no save\n");

	if(argc > 3)
	{
		core->runFrame(core);
		FILE *const f = fopen(argv[3], "wb");
		fprintf(f, "P6 240 160 255\n");
		for(int i = 0; i < 240 * 160; i++) fwrite(&video[i], 1, 3, f);
		fclose(f);
	}
	return 0;
}
