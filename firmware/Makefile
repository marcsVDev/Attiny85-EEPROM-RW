# ATtiny85 Digispark EEPROM & SPI Flash Programmer Firmware Makefile
MCU     := attiny85
F_CPU   := 16500000UL
TARGET  := attiny_eeprom

CC      := avr-gcc
OBJCOPY := avr-objcopy
SIZE    := avr-size

USBDRV  := ../vendor/v-usb/usbdrv
MICRO   := $(shell which micronucleus 2>/dev/null || echo ../tools/micronucleus)

CFLAGS  := -Wall -Wextra -Os -mmcu=$(MCU) -DF_CPU=$(F_CPU) \
           -I. -I$(USBDRV) -I../common \
           -ffunction-sections -fdata-sections -fpack-struct -fshort-enums
ASFLAGS := -x assembler-with-cpp -mmcu=$(MCU) -DF_CPU=$(F_CPU) -I. -I$(USBDRV)
LDFLAGS := -mmcu=$(MCU) -Wl,--gc-sections

BUILD   := obj
OBJS    := $(BUILD)/main.o $(BUILD)/i2c.o $(BUILD)/spi.o $(BUILD)/usbdrv.o $(BUILD)/usbdrvasm.o

.PHONY: all clean size flash

all: $(TARGET).hex size

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/main.o: main.c usbconfig.h i2c.h spi.h ../common/protocol.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/i2c.o: i2c.c i2c.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/spi.o: spi.c spi.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/usbdrv.o: $(USBDRV)/usbdrv.c usbconfig.h | $(BUILD)
	$(CC) $(CFLAGS) -Wno-unused-parameter -c $< -o $@

$(BUILD)/usbdrvasm.o: $(USBDRV)/usbdrvasm.S usbconfig.h | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

$(TARGET).elf: $(OBJS)
	$(CC) $(LDFLAGS) $^ -o $@

$(TARGET).hex: $(TARGET).elf
	$(OBJCOPY) -j .text -j .data -O ihex $< $@

size: $(TARGET).elf
	@echo "=== ATtiny85 Memory Usage (Digispark Micronucleus limit ~6012 B flash / 512 B RAM) ==="
	$(SIZE) -C --mcu=$(MCU) $(TARGET).elf

flash: $(TARGET).hex
	@if [ ! -x "$(MICRO)" ]; then \
		echo "ERROR: micronucleus nao encontrado. Execute: ./scripts/setup_arch.sh"; \
		exit 1; \
	fi
	@echo ">>> Desconecte o Digispark (se estiver conectado) e conecte agora..."
	$(MICRO) --run $(TARGET).hex

clean:
	rm -rf $(BUILD) $(TARGET).elf $(TARGET).hex
