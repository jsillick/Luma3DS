ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

include $(DEVKITARM)/base_rules

# Remote input for DS games. Flat binary for the ARM7 that gets embedded into the Arm9 part of Luma
TARGET	:=	twl_remote_input
BUILD	:=	build
OUT		:=	bin

# In the extra RAM that only the 3DS has. The address can't be changed later
ADDRESS	:=	0x0DFCC000

ARCH	:=	-mcpu=arm7tdmi -mthumb -mthumb-interwork
CFLAGS	:=	-g -O2 -DNDEBUG -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fomit-frame-pointer \
			-ffunction-sections -fdata-sections $(ARCH) -Iinclude
LDFLAGS	:=	-g $(ARCH) -nostdlib -T linker_arm7.ld -Wl,--defsym=__run_start__=$(ADDRESS) \
			-Wl,--gc-sections,-Map,$(BUILD)/$(TARGET).map

SOURCES	:=	$(addprefix source/arm7/,host.c launcher.c launcher.s main.c tmio.c start.s) \
			$(addprefix source/wifi/,ar6k_boot.c ar6k_htc.c ar6k_sdio.c ar6k_wmi.c input_redirection.c net.c wifi.c wpa.c \
			wpa_crypto.c)
OBJECTS	:=	$(patsubst source/%,$(BUILD)/%.o,$(SOURCES))

.PHONY: all clean

all: $(OUT)/$(TARGET).bin

clean:
	@rm -rf $(BUILD) $(OUT)

$(OUT)/$(TARGET).bin: $(BUILD)/$(TARGET).elf
	@mkdir -p $(@D)
	@$(OBJCOPY) -O binary $< $@
	@echo built ... $(notdir $@)

# Only memcpy() and similar from newlib. There is no startup code and no system
$(BUILD)/$(TARGET).elf: $(OBJECTS) linker_arm7.ld
	@$(CC) $(LDFLAGS) $(OBJECTS) -lc -lgcc -o $@

$(BUILD)/%.c.o: source/%.c
	@mkdir -p $(@D)
	@echo $(notdir $<)
	@$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/%.s.o: source/%.s
	@mkdir -p $(@D)
	@echo $(notdir $<)
	@$(CC) $(ARCH) -x assembler-with-cpp -Iinclude -c $< -o $@

-include $(OBJECTS:.o=.d)
