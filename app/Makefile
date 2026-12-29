# ATtiny85 EEPROM Programmer - SDL3 Desktop App Makefile
CC      := gcc
TARGET  := eeprom_gui

PKG_CFLAGS := $(shell pkg-config --cflags sdl3 sdl3-ttf libusb-1.0)
PKG_LIBS   := $(shell pkg-config --libs sdl3 sdl3-ttf libusb-1.0)

CFLAGS  := -O2 -Wall -Wextra -std=c11 -D_DEFAULT_SOURCE -I../common $(PKG_CFLAGS)
LDFLAGS := $(PKG_LIBS) -lm -lpthread

SRCS    := main.c chips.c usb_dev.c ui.c
OBJS    := $(SRCS:.c=.o)

.PHONY: all clean run

all: $(TARGET)

%.o: %.c chips.h usb_dev.h ui.h ../common/protocol.h
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(OBJS) $(TARGET)
