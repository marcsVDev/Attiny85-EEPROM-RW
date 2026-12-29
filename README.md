# ATtiny85 Digispark EEPROM Programmer (CH341-Style) — Pure C + SDL3

Gravador e leitor de EEPROMs **I2C 24Cxx** (`24C01` até `24C512`) feito 100% em **C**:
- **Firmware ATtiny85** (`firmware/`): C + AVR-GCC + V-USB (16.5 MHz PLL interno, compatível com Micronucleus).
- **Aplicativo Desktop** (`app/`): C + SDL3 + SDL3_ttf + libusb-1.0.

## Pinagem (Digispark ATtiny85 ↔ EEPROM 24Cxx DIP-8)

Olhando o chip DIP-8 **de cima** com o chanfro (`U`) para cima:

```text
           chanfro (U)
         +-----U-----+
  A0  1 -| ●         |- 8  VCC (5V)
  A1  2 -|   24Cxx   |- 7  WP  (GND para liberar gravacao)
  A2  3 -|  EEPROM   |- 6  SCL (P2 + pull-up 4.7k -> 5V)
 GND  4 -|           |- 5  SDA (P0 + pull-up 4.7k -> 5V)
         +-----------+
```

| Pino EEPROM | Nome | Digispark ATtiny85 | Observação |
| :---: | :---: | :---: | :--- |
| 1, 2, 3 | `A0, A1, A2` | `GND` | Endereço I2C `0x50` |
| 4 | `GND` | `GND` | Terra |
| 5 | `SDA` | `P0` (`PB0`) | Resistor **pull-up 4.7 kΩ** para `5V` |
| 6 | `SCL` | `P2` (`PB2`) | Resistor **pull-up 4.7 kΩ** para `5V` |
| 7 | `WP` | `GND` | Libera gravação (`VCC` bloqueia escrita) |
| 8 | `VCC` | `5V` | Alimentação |

> **Atenção:** `P1` é o LED de atividade onboard. **Não conecte nada em `P3` e `P4`** (são usados pelo USB). `P5` (RESET) fica livre.

## Setup completo no Arch Linux

Execute uma única vez para instalar dependências (`avr-gcc`, `avr-libc`, `avr-binutils`, `libusb-compat`, `sdl3`, `sdl3_ttf`), baixar V-USB/Micronucleus, instalar regras `udev` e compilar tudo:

```bash
./scripts/setup_arch.sh
```

## Compilar, gravar no Digispark e rodar o App

```bash
# Compilar firmware ATtiny85 + app SDL3
make all

# Enviar o firmware para o Digispark via Micronucleus
# (desconecte o Digispark, rode o comando e conecte quando solicitado)
make flash

# Abrir o aplicativo gráfico em SDL3
make run
```

## Recursos do App SDL3

- **4 Modos de Visualização** (`F1`–`F4`):
  - **Hex Editor (`F1`)**: editor hexadecimal clássico estilo CH341 com coluna ASCII e edição direta (`Tab` alterna Hex/ASCII).
  - **Modo Texto (`F2`)**: fluxo contínuo decodificado em ASCII, HEX, BIN ou DEC, clicável e editável + botão Copiar.
  - **Modo CSV (`F3`)**: alterna entre **CSV Detalhado** (`Offset,Hex,Dec,Bin,ASCII`) e **CSV Matriz 16 colunas**, com **Importar/Exportar `.csv`** e Copiar.
  - **Array em Células (`F4`)**: grade interativa em células com índice, código de cores e edição direta em qualquer formato.
- **4 Formatos de Decodificação** (`F5`–`F8`): **ASCII**, **HEX**, **BIN** (8 bits) e **DEC** (0..255).
- **Inspetor de Byte**: mostra todos os 4 formatos simultaneamente + **8 botões clicáveis (`b7..b0`)** para inverter bits individualmente + `u16 LE` / `u32 LE` + `CRC32` / `SUM16`.
- **Operações Hardware**: `Scan I2C`, `Ler Chip`, `Gravar Chip`, `Verificar`, `Blank?`, `Apagar Chip`, `LED` (teste USB), `Abrir/Salvar .bin`.
