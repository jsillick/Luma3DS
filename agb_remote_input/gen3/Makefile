# Builds the code for the Pokemon games as a C array. Needs devkitARM.
CC      := $(DEVKITARM)/bin/arm-none-eabi-gcc
OBJCOPY := $(DEVKITARM)/bin/arm-none-eabi-objcopy
CFLAGS  := -mcpu=arm7tdmi -mthumb -mthumb-interwork -Os -std=gnu11 -Wall -Wextra -Werror -ffreestanding \
           -fno-tree-loop-distribute-patterns

BUILD   := ../build
HEADERS := ../include/gen3_proto.h ../include/gen3_patch.h

$(BUILD)/gen3_client.h: source/client.c source/start.s linker.ld $(HEADERS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -nostdlib -T linker.ld source/start.s source/client.c -lgcc -o $(BUILD)/gen3_client.elf
	$(OBJCOPY) -O binary -j .all $(BUILD)/gen3_client.elf $(BUILD)/gen3_client.bin
	(echo 'static const unsigned char gen3_client_bin[] __attribute__((aligned(4))) = {'; \
	 od -An -v -tu1 $(BUILD)/gen3_client.bin | sed '/^ *$$/d; s/  */,/g; s/^,//; s/$$/,/'; echo '};') > $@
