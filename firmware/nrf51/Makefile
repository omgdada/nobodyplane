# nRF51822 固件（机载无线网桥）
#
#   make            编译 -> build/nrf51.hex
#   make flash      用 pyOCD 烧录（ST-Link，SWD 接机体板 J1 第 5/6 脚）

TARGET   = nrf51
BUILD    = build

PREFIX  ?= arm-none-eabi-
CC       = $(PREFIX)gcc
AS       = $(PREFIX)gcc -x assembler-with-cpp
CP       = $(PREFIX)objcopy
SZ       = $(PREFIX)size

LDSCRIPT = nrf51.ld

C_SOURCES = \
  Core/main.c \
  Core/timebase.c \
  Core/batt.c \
  Core/uart.c

ASM_SOURCES = Core/startup_nrf51.s

C_INCLUDES = -ICore -Ivendor

C_DEFS = -DNRF51822_XXAA

MCU = -mcpu=cortex-m0 -mthumb
OPT = -Os -g3

CFLAGS  = $(MCU) $(C_DEFS) $(C_INCLUDES) $(OPT) -std=gnu11 -Wall $(EXTRA)
CFLAGS += -fdata-sections -ffunction-sections -MMD -MP

LDFLAGS  = $(MCU) -T$(LDSCRIPT) -Wl,--gc-sections -Wl,-Map=$(BUILD)/$(TARGET).map
LDFLAGS += -specs=nano.specs -specs=nosys.specs

OBJECTS  = $(addprefix $(BUILD)/,$(notdir $(C_SOURCES:.c=.o)))
vpath %.c $(sort $(dir $(C_SOURCES)))
OBJECTS += $(addprefix $(BUILD)/,$(notdir $(ASM_SOURCES:.s=.o)))
vpath %.s $(sort $(dir $(ASM_SOURCES)))

all: $(BUILD)/$(TARGET).elf $(BUILD)/$(TARGET).hex

$(BUILD)/%.o: %.c Makefile | $(BUILD)
	$(CC) -c $(CFLAGS) $< -o $@

$(BUILD)/%.o: %.s Makefile | $(BUILD)
	$(AS) -c $(CFLAGS) $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJECTS) $(LDSCRIPT) Makefile
	$(CC) $(OBJECTS) $(LDFLAGS) -o $@
	$(SZ) $@

$(BUILD)/%.hex: $(BUILD)/%.elf
	$(CP) -O ihex $< $@

$(BUILD):
	@mkdir -p $@

flash: all
	python -m pyocd flash -t nrf51822 --format hex $(BUILD)/$(TARGET).hex

erase:
	python -m pyocd erase -t nrf51822 --mass

clean:
	@rm -rf $(BUILD)

.PHONY: all clean flash erase

-include $(wildcard $(BUILD)/*.d)
