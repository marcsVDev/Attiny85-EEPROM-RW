.PHONY: all firmware app flash run clean setup

all: firmware app

firmware:
	$(MAKE) -C firmware all

app:
	$(MAKE) -C app all

flash: firmware
	$(MAKE) -C firmware flash

run: app
	./app/eeprom_gui

setup:
	chmod +x scripts/setup_arch.sh
	./scripts/setup_arch.sh

clean:
	$(MAKE) -C firmware clean
	$(MAKE) -C app clean
