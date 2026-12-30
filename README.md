# ATtiny85 Digispark Dual I2C + SPI EEPROM / Flash Programmer (CH341-Style) — Pure C + SDL3

Gravador e leitor dual-mode feito 100% em **C**:
- **I2C 24Cxx EEPROM** (`24C01` até `24C512`)
- **SPI 25xxx / NOR Flash 3-Fios Open-Drain** (`MX25L4005`, `MX25L2005..6405`, `W25Q40..128`, `GD25Q32/64`, `25LC080..512`)
- **Firmware ATtiny85** (`firmware/`): C + AVR-GCC + V-USB (16.5 MHz PLL interno, ~4.0 KB Flash / 130 B RAM).
- **Aplicativo Desktop** (`app/`): C + SDL3 + SDL3_ttf + libusb-1.0.

---

## Pinagem 1 — I2C 24Cxx EEPROM (5V)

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

---

## Pinagem 2 — SPI NOR Flash `MX25L4005` / `W25Qxx` (3.3V ONLY — 3 Fios Open-Drain!)

> **⚠️ ATENÇÃO:** O **MX25L4005** (e toda linha W25Qxx / MX25Lxx) trabalha exclusivamente em **3.3V** (máx. 3.6V). **NUNCA ligue 5V direto nos pinos do chip!**
> O firmware opera `P0` e `P2` em modo **open-drain puro** (nunca injeta 5V neles), e o `/CS` (`P1`) passa por um divisor resistivo simples `1 kΩ / 2 kΩ` para descer 5V → 3.3V.

Olhando o **MX25L4005** (DIP-8 ou SOIC-8) **de cima** com o chanfro (`U`) / bolinha para cima:

```text
           chanfro (U)
         +-----U-----+
 /CS  1 -| ●         |- 8  VCC  (3.3V!)
  SO  2 -| MX25L4005 |- 7 /HOLD (3.3V!)
 /WP  3 -|  (512 KB) |- 6  SCLK (P2 + pull-up 4.7k -> 3.3V)
 GND  4 -|           |- 5  SI   (P0 + pull-up 4.7k -> 3.3V)
         +-----------+
```

### Esquema completo de ligação (MX25L4005 em 3.3V sem precisar de CI conversor)

```text
  Fonte 3.3V (ex.: AMS1117-3.3 alimentado pelo 5V e GND do Digispark)
       3.3V ────┬───────────────┬──────────────┬────────► Pinos 8 (VCC), 3 (/WP), 7 (/HOLD)
                │               │              │
             [4.7kΩ]         [4.7kΩ]           │
                │               │              │
  P0 (PB0) ─────┴───────┬───────┼──────────────┼────────► Pino 5 (SI / MOSI)
                        │       │              │
                     [1 kΩ]     │              │
                        └───────┼──────────────┼────────► Pino 2 (SO / MISO)
                                │
  P2 (PB2) ─────────────────────┴───────────────────────► Pino 6 (SCLK / CLK)

  P1 (PB1) ────[1 kΩ]───┬───────────────────────────────► Pino 1 (/CS)
                        │
                     [2 kΩ]  (ou 2.2 kΩ)
                        │
  GND ──────────────────┴───────────────────────────────► Pino 4 (GND) + GND do AMS1117-3.3
```
### Imagens (Funcionando no modo SPI)
![imagem1](imgs/imagem1.png)
![imagem2](imgs/imagem2.png)


### Lista de peças para SPI 3.3V (MX25L4005)
- 1× Regulador **3.3V** (ex.: `AMS1117-3.3` + capacitor 10 µF na saída, ou fonte externa 3.3V com **GND em comum** com o Digispark)
- 2× Resistores **2.2 kΩ a 4.7 kΩ** (pull-ups de `P0` e `P2` para **3.3V** — `2.2 kΩ` recomendado para bordas de clock mais limpas!)
- 2× Resistores **1 kΩ** (1 entre `SI` e `SO`; 1 na série do divisor de `P1`)
- 1× Resistor **2 kΩ** (ou **2.2 kΩ**, do pino `/CS` para `GND` formando o divisor 5V→3.3V)

> **Não conecte nada em `P3` e `P4`** (são usados pelo USB). `P5` (RESET) fica livre!
> Para EEPROMs SPI **5V** (`25LC256`, `25LC512`), o esquema é idêntico trocando `3.3V` por `5V` e ligando `P1` direto em `/CS` (sem o divisor `1k/2k`).

---

## Setup completo no Arch Linux

```bash
./scripts/setup_arch.sh
```

## Compilar, gravar no Digispark e rodar o App

```bash
# Compilar firmware ATtiny85 + app SDL3
make all

# Atualizar o firmware no Digispark via Micronucleus
make flash

# Abrir o aplicativo gráfico em SDL3
make run
```

No app SDL3, clique em **`SPI 25xxx`** no topo (já vem com **`MX25L4005 (512 KB)`** selecionado) e clique em **`Detectar ID`** — deve retornar **`JEDEC: C2 20 13 (Macronix)`**!

## Recursos do App SDL3

- **4 Modos de Visualização** (`F1`–`F4`): **Hex Editor**, **Modo Texto**, **Modo CSV** (Detalhado e Matriz 16 colunas, com Import/Export `.csv`), e **Array em Células**.
- **4 Formatos de Decodificação** (`F5`–`F8`): **ASCII**, **HEX**, **BIN** (8 bits) e **DEC** (0..255).
- **Inspetor de Byte**: mostra todos os 4 formatos ao mesmo tempo + **8 botões clicáveis (`b7..b0`)** + `u16/u32 LE` + `CRC32/SUM16`.
- **Operações Hardware**: `Scan I2C` / `Detectar ID (JEDEC)`, `Ler Chip`, `Gravar Chip` (faz Unlock BP + Chip Erase automático em NOR Flash), `Verificar`, `Blank?`, `Apagar Chip`, `Abrir/Salvar .bin`.
