# ????????TM32F411CEU6??#
# ??Windows PowerShell ???
#   make            ????????? build/drone.elf / .hex / .bin
#   make clean
#
# ?????? STM32CubeIDE ????????????????????????????????????
TARGET   = drone
BUILD    = build

PREFIX  ?= arm-none-eabi-
CC       = $(PREFIX)gcc
AS       = $(PREFIX)gcc -x assembler-with-cpp
CP       = $(PREFIX)objcopy
SZ       = $(PREFIX)size

LDSCRIPT = STM32F411CEUx_FLASH.ld

# cfg 扇区 3 从 0x0800C000（48 KB）开始；留 1 KB guard band：
# 软预算 44 KB（评审），硬上限 47 KB（链接/构建失败）。
FLASH_CFG_ADDR   = 49152
FLASH_HARD_LIMIT = 48128
FLASH_SOFT_LIMIT = 45056
PYTHON ?= python

C_SOURCES = \
  Core/main.c \
  Core/clock.c \
  Core/uart.c \
  Core/led.c \
  Core/status.c \
  Core/i2c_probe.c \
  Core/usb_cdc.c \
  App/imu.c \
  App/motor.c \
  App/rc_rx.c \
  App/fc.c \
  App/pid_core.c \
  App/mix_core.c \
  App/proto_crc.c \
  App/preflight_core.c \
  App/batt.c \
  App/tlm.c \
  App/cli.c \
  App/cfg.c \
  App/bb.c \
  App/baro.c \
  App/baro_calc.c \
  App/app_tasks.c \
  Core/pwm.c \
  vendor/cmsis/device/system_stm32f4xx.c \
  vendor/freertos/tasks.c \
  vendor/freertos/queue.c \
  vendor/freertos/list.c \
  vendor/freertos/portable/GCC/ARM_CM4F/port.c \
  vendor/freertos/portable/MemMang/heap_4.c

# IMU_SOFT=1 时用软件模拟 I2C（PB4/PB5，接外部 GY-9250 模块）
# 默认 0 用硬件 I2C1（PB8/PB9，板载 MPU9250）
IMU_SOFT ?= 0
ifeq ($(IMU_SOFT),1)
C_SOURCES += Core/i2c_soft.c
C_DEFS += -DIMU_SOFT=1
else
C_SOURCES += Core/i2c.c
endif

ASM_SOURCES = vendor/cmsis/device/startup_stm32f411xe.s

C_INCLUDES = \
  -ICore \
  -IApp \
  -Ivendor/cmsis/core \
  -Ivendor/cmsis/device \
  -Ivendor/freertos/include \
  -Ivendor/freertos/portable/GCC/ARM_CM4F

CLK_MHZ ?= 48
C_DEFS += -DSTM32F411xE -DCLK_MHZ=$(CLK_MHZ)
ifdef WS
C_DEFS += -DWS=$(WS)
endif

MCU = -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
OPT = -Og -g3

CFLAGS  = $(MCU) $(C_DEFS) $(C_INCLUDES) $(OPT) -std=gnu11 -Wall
CFLAGS += -fdata-sections -ffunction-sections -MMD -MP

LDFLAGS  = $(MCU) -T$(LDSCRIPT) -Wl,--gc-sections -Wl,-Map=$(BUILD)/$(TARGET).map
LDFLAGS += -specs=nano.specs -specs=nosys.specs -lm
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
	@$(PYTHON) -c "import os,sys; n=os.path.getsize('$@'); hard=$(FLASH_HARD_LIMIT); soft=$(FLASH_SOFT_LIMIT); print('flash image: %d / %d B (%.1f%% of 47 KB hard budget)' % (n, hard, 100.0*n/hard)); print('  headroom: %d B (soft budget %d B)' % (hard - n, soft)); print('  WARNING: over soft budget' if n > soft else '  soft budget: OK'); sys.exit(1 if n > hard else 0)"

$(BUILD):
	@mkdir -p $@

clean:
	@rm -rf $(BUILD)

.PHONY: all clean

-include $(wildcard $(BUILD)/*.d)
