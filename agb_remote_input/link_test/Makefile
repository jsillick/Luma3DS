# Builds link_test.gba. Needs devkitARM and gbafix.
CC      := $(DEVKITARM)/bin/arm-none-eabi-gcc
OBJCOPY := $(DEVKITARM)/bin/arm-none-eabi-objcopy
CFLAGS  := -mcpu=arm7tdmi -mthumb -mthumb-interwork -O2 -std=gnu17 -Wall -Wextra

link_test.gba: source/main.c ../include/link_test_proto.h
	$(CC) $(CFLAGS) $< -specs=gba.specs -o link_test.elf
	$(OBJCOPY) -O binary link_test.elf $@
	gbafix $@ -tLINKTEST -c2LTE -m00

clean:
	rm -f link_test.elf link_test.gba

.PHONY: clean
