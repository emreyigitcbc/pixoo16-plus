TARGET := pixoo16_custom
BUILD  := build

CC      := arm-none-eabi-gcc
OBJCOPY := arm-none-eabi-objcopy
SIZE    := arm-none-eabi-size

SRCS := \
	src/startup.c \
	src/matrix.c \
	src/uart_proto.c \
	src/main.c

OBJS := $(patsubst src/%.c,$(BUILD)/%.o,$(SRCS))

CFLAGS := \
	-mcpu=cortex-m3 -mthumb -std=c99 \
	-Os -ffunction-sections -fdata-sections \
	-Wall -Wextra -Werror \
	-Isrc

LDFLAGS := \
	-T gd32f130f4.ld \
	-nostdlib -Wl,--gc-sections \
	-Wl,-Map=$(BUILD)/$(TARGET).map

.PHONY: all clean flash

all: $(BUILD)/$(TARGET).bin

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJS) gd32f130f4.ld
	$(CC) $(CFLAGS) $(OBJS) $(LDFLAGS) -o $@
	$(SIZE) $@

$(BUILD)/$(TARGET).bin: $(BUILD)/$(TARGET).elf
	$(OBJCOPY) -O binary $< $@

flash: $(BUILD)/$(TARGET).bin
	openocd -f ../openocd.cfg -c "program $< 0x08000000 verify reset exit"

clean:
	rm -rf $(BUILD)
