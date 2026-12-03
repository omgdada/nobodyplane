# ????????TM32F103C8T6??#
# ??Windows PowerShell ???
#   make            ????????? build/controller.elf / .hex / .bin
#   make clean
#
# ?????? STM32CubeIDE ??????????????????????#   C:\ST\STM32CubeIDE_1.15.1\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.\
#   gnu-tools-for-stm32.12.3.rel1.win32_1.0.100.202403111256\tools\bin

TARGET   = controller
BUILD    = build

PREFIX  ?= arm-none-eabi-
CC       = $(PREFIX)gcc
AS       = $(PREFIX)gcc -x assembler-with-cpp
CP       = $(PREFIX)objcopy
SZ       = $(PREFIX)size

LDSCRIPT = STM32F103C8Tx_FLASH.ld

C_SOURCES = \
  Core/main.c \
  Core/clock.c \
  Core/uart.c \
  Core/adc.c \
  Core/spi.c \
  App/stick.c \
  App/keys.c \
  App/oled.c \
  App/font.c \
  App/nrf24.c \
  App/rc.c \
  App/tlm.c \
  App/app_state.c \
  App/app_tasks.c \
  App/rc_tx.c \
  App/ui.c \
  App/led.c \
  App/wdg.c \
  vendor/freertos/tasks.c \
  vendor/freertos/queue.c \
  vendor/freertos/list.c \
  vendor/freertos/portable/GCC/ARM_CM3/port.c \
  vendor/freertos/portable/MemMang/heap_4.c \
  vendor/cmsis/device/system_stm32f1xx.c

ASM_SOURCES = vendor/cmsis/device/startup_stm32f103xb.s

C_INCLUDES = \
  -ICore \
  -IApp \
  -Ivendor/cmsis/core \
  -Ivendor/cmsis/device \
  -Ivendor/freertos/include \
  -Ivendor/freertos/portable/GCC/ARM_CM3

C_DEFS = -DSTM32F103xB

MCU = -mcpu=cortex-m3 -mthumb
OPT = -Og -g3

CFLAGS  = $(MCU) $(C_DEFS) $(C_INCLUDES) $(OPT) -std=gnu11 -Wall
CFLAGS += -fdata-sections -ffunction-sections -MMD -MP

LDFLAGS  = $(MCU) -T$(LDSCRIPT) -Wl,--gc-sections -Wl,-Map=$(BUILD)/$(TARGET).map
LDFLAGS += -specs=nano.specs -specs=nosys.specs
# GNU ld 12 会对 .data(RAM AT> FLASH) 报 RWX 段警告；MCU 没有 MMU，这条无意义
LDFLAGS += -Wl,--no-warn-rwx-segments

OBJECTS  = $(addprefix $(BUILD)/,$(notdir $(C_SOURCES:.c=.o)))
vpath %.c $(sort $(dir $(C_SOURCES)))
OBJECTS += $(addprefix $(BUILD)/,$(notdir $(ASM_SOURCES:.s=.o)))
vpath %.s $(sort $(dir $(ASM_SOURCES)))

all: $(BUILD)/$(TARGET).elf $(BUILD)/$(TARGET).hex $(BUILD)/$(TARGET).bin

$(BUILD)/%.o: %.c Makefile | $(BUILD)
	$(CC) -c $(CFLAGS) $< -o $@

$(BUILD)/%.o: %.s Makefile | $(BUILD)
	$(AS) -c $(CFLAGS) $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJECTS) $(LDSCRIPT) Makefile
	$(CC) $(OBJECTS) $(LDFLAGS) -o $@
	$(SZ) $@

$(BUILD)/%.hex: $(BUILD)/%.elf
	$(CP) -O ihex $< $@

$(BUILD)/%.bin: $(BUILD)/%.elf
	$(CP) -O binary -S $< $@

$(BUILD):
	@mkdir -p $@

clean:
	@rm -rf $(BUILD)

.PHONY: all clean

-include $(wildcard $(BUILD)/*.d)
