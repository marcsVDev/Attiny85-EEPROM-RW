#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

echo "============================================================"
echo "  ATtiny85 Digispark EEPROM Programmer - Setup Arch Linux"
echo "============================================================"
echo

echo "[1/5] Instalando pacotes AVR, SDL3 e libusb via pacman..."
sudo pacman -S --needed --noconfirm \
    avr-gcc avr-libc avr-binutils \
    libusb libusb-compat \
    sdl3 sdl3_ttf \
    make gcc pkgconf git

echo
echo "[2/5] Baixando dependencias (V-USB e Micronucleus)..."
mkdir -p "${ROOT_DIR}/vendor"
if [ ! -d "${ROOT_DIR}/vendor/v-usb" ]; then
    git clone --depth 1 https://github.com/obdev/v-usb.git "${ROOT_DIR}/vendor/v-usb"
fi
if [ ! -d "${ROOT_DIR}/vendor/micronucleus" ]; then
    git clone --depth 1 https://github.com/micronucleus/micronucleus.git "${ROOT_DIR}/vendor/micronucleus"
fi

echo
echo "[3/5] Compilando ferramenta CLI 'micronucleus'..."
mkdir -p "${ROOT_DIR}/tools"
make -C "${ROOT_DIR}/vendor/micronucleus/commandline" clean
make -C "${ROOT_DIR}/vendor/micronucleus/commandline" STATIC=""
cp "${ROOT_DIR}/vendor/micronucleus/commandline/micronucleus" "${ROOT_DIR}/tools/micronucleus"
sudo install -m 0755 "${ROOT_DIR}/tools/micronucleus" /usr/local/bin/micronucleus

echo
echo "[4/5] Instalando regras udev para Digispark (Micronucleus + ATtiny85-EEPROM)..."
sudo install -m 0644 "${ROOT_DIR}/udev/49-digispark-eeprom.rules" /etc/udev/rules.d/49-digispark-eeprom.rules
sudo udevadm control --reload-rules
sudo udevadm trigger

echo
echo "[5/5] Compilando firmware ATtiny85 e aplicativo SDL3..."
make -C "${ROOT_DIR}" all

echo
echo "============================================================"
echo "  Setup concluido com sucesso!"
echo "  Para gravar o firmware no Digispark:  make flash"
echo "  Para abrir o app SDL3:                make run"
echo "============================================================"
