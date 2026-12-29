#include "chips.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static const EepromChip g_chips[] = {
    /* ==================== I2C 24Cxx EEPROMs ==================== */
    { "24C01",    BUS_I2C,     128u,   8u, 1u, 0u, false, false, 0,    0,    0    },
    { "24C02",    BUS_I2C,     256u,   8u, 1u, 0u, false, false, 0,    0,    0    },
    { "24C04",    BUS_I2C,     512u,  16u, 1u, 1u, false, false, 0,    0,    0    },
    { "24C08",    BUS_I2C,    1024u,  16u, 1u, 2u, false, false, 0,    0,    0    },
    { "24C16",    BUS_I2C,    2048u,  16u, 1u, 3u, false, false, 0,    0,    0    },
    { "24C32",    BUS_I2C,    4096u,  32u, 2u, 0u, false, false, 0,    0,    0    },
    { "24C64",    BUS_I2C,    8192u,  32u, 2u, 0u, false, false, 0,    0,    0    },
    { "24C128",   BUS_I2C,   16384u,  64u, 2u, 0u, false, false, 0,    0,    0    },
    { "24C256",   BUS_I2C,   32768u,  64u, 2u, 0u, false, false, 0,    0,    0    },
    { "24C512",   BUS_I2C,   65536u, 128u, 2u, 0u, false, false, 0,    0,    0    },

    /* ==================== SPI NOR Flash (3.3V) ==================== */
    { "MX25L4005",  BUS_SPI,   524288u, 256u, 3u, 0u, true,  true,  0xC2, 0x20, 0x13 },
    { "MX25L2005",  BUS_SPI,   262144u, 256u, 3u, 0u, true,  true,  0xC2, 0x20, 0x12 },
    { "MX25L8005",  BUS_SPI,  1048576u, 256u, 3u, 0u, true,  true,  0xC2, 0x20, 0x14 },
    { "MX25L1605",  BUS_SPI,  2097152u, 256u, 3u, 0u, true,  true,  0xC2, 0x20, 0x15 },
    { "MX25L3205",  BUS_SPI,  4194304u, 256u, 3u, 0u, true,  true,  0xC2, 0x20, 0x16 },
    { "MX25L6405",  BUS_SPI,  8388608u, 256u, 3u, 0u, true,  true,  0xC2, 0x20, 0x17 },
    { "W25Q40",     BUS_SPI,   524288u, 256u, 3u, 0u, true,  true,  0xEF, 0x40, 0x13 },
    { "W25Q80",     BUS_SPI,  1048576u, 256u, 3u, 0u, true,  true,  0xEF, 0x40, 0x14 },
    { "W25Q16",     BUS_SPI,  2097152u, 256u, 3u, 0u, true,  true,  0xEF, 0x40, 0x15 },
    { "W25Q32",     BUS_SPI,  4194304u, 256u, 3u, 0u, true,  true,  0xEF, 0x40, 0x16 },
    { "W25Q64",     BUS_SPI,  8388608u, 256u, 3u, 0u, true,  true,  0xEF, 0x40, 0x17 },
    { "W25Q128",    BUS_SPI, 16777216u, 256u, 3u, 0u, true,  true,  0xEF, 0x40, 0x18 },
    { "GD25Q32",    BUS_SPI,  4194304u, 256u, 3u, 0u, true,  true,  0xC8, 0x40, 0x16 },
    { "GD25Q64",    BUS_SPI,  8388608u, 256u, 3u, 0u, true,  true,  0xC8, 0x40, 0x17 },

    /* ==================== SPI 25xxx EEPROMs (5V / 3.3V) ==================== */
    { "25LC080",    BUS_SPI,     1024u,  16u, 2u, 0u, false, false, 0,    0,    0    },
    { "25LC640",    BUS_SPI,     8192u,  32u, 2u, 0u, false, false, 0,    0,    0    },
    { "25LC256",    BUS_SPI,    32768u,  64u, 2u, 0u, false, false, 0,    0,    0    },
    { "25LC512",    BUS_SPI,    65536u, 128u, 2u, 0u, false, false, 0,    0,    0    },
};

const EepromChip *chip_get(int index) {
    int n = (int)(sizeof(g_chips) / sizeof(g_chips[0]));
    if (index < 0) index = 0;
    if (index >= n) index = n - 1;
    return &g_chips[index];
}

int chip_count(void) {
    return (int)(sizeof(g_chips) / sizeof(g_chips[0]));
}

int chip_first_for_bus(BusMode bus) {
    int n = chip_count();
    for (int i = 0; i < n; i++) {
        if (g_chips[i].bus == bus) return i;
    }
    return 0;
}

int chip_next_for_bus(int current_idx, BusMode bus, int delta) {
    int n = chip_count();
    int step = (delta >= 0) ? 1 : -1;
    int idx = current_idx;
    for (int tries = 0; tries < n; tries++) {
        idx = (idx + step + n) % n;
        if (g_chips[idx].bus == bus) return idx;
    }
    return chip_first_for_bus(bus);
}

int chip_find_by_jedec(uint8_t mfr, uint8_t type, uint8_t cap) {
    int n = chip_count();
    for (int i = 0; i < n; i++) {
        if (g_chips[i].bus == BUS_SPI &&
            g_chips[i].jedec_mfr == mfr &&
            g_chips[i].jedec_type == type &&
            g_chips[i].jedec_cap == cap) {
            return i;
        }
    }
    /* Fallback: match by capacity byte if valid Macronix/Winbond/GD density (0x12..0x18) */
    if (cap >= 0x12 && cap <= 0x18) {
        uint32_t expected_sz = 1u << cap;
        for (int i = 0; i < n; i++) {
            if (g_chips[i].bus == BUS_SPI && g_chips[i].is_nor_flash &&
                g_chips[i].size_bytes == expected_sz) {
                return i;
            }
        }
    }
    return -1;
}

const char *chip_jedec_vendor_name(uint8_t mfr) {
    switch (mfr) {
    case 0xC2: return "Macronix";
    case 0xEF: return "Winbond";
    case 0xC8: return "GigaDevice";
    case 0x1C: return "EON";
    case 0xBF: return "SST/Microchip";
    case 0x20: return "Micron/ST";
    case 0x9D: return "ISSI";
    case 0x1F: return "Adesto/Atmel";
    default:   return "Desconhecido";
    }
}

void chip_encode_address(const EepromChip *chip, uint8_t base_dev7, uint32_t offset,
                         uint8_t *out_dev7, uint16_t *out_mem_addr) {
    if (chip->addr_bytes == 1u) {
        uint8_t bank_mask = (uint8_t)((1u << chip->bank_addr_bits) - 1u);
        uint8_t bank_bits = (uint8_t)((offset >> 8) & bank_mask);
        *out_dev7 = (uint8_t)((base_dev7 & (uint8_t)~bank_mask) | bank_bits);
        *out_mem_addr = (uint16_t)(offset & 0xFFu);
    } else {
        *out_dev7 = base_dev7;
        *out_mem_addr = (uint16_t)(offset & 0xFFFFu);
    }
}

void format_size_human(uint32_t bytes, char *buf, size_t buf_sz) {
    if (bytes >= 1048576u) {
        snprintf(buf, buf_sz, "%u MB", bytes / 1048576u);
    } else if (bytes >= 1024u) {
        snprintf(buf, buf_sz, "%u KB", bytes / 1024u);
    } else {
        snprintf(buf, buf_sz, "%u B", bytes);
    }
}

void format_byte_bin(uint8_t val, char *buf, size_t buf_sz) {
    if (buf_sz < 9) {
        if (buf_sz > 0) buf[0] = '\0';
        return;
    }
    for (int i = 0; i < 8; i++) {
        buf[i] = (val & (1u << (7 - i))) ? '1' : '0';
    }
    buf[8] = '\0';
}

void format_byte_ascii_label(uint8_t val, char *buf, size_t buf_sz) {
    if (val >= 0x20 && val <= 0x7E) {
        snprintf(buf, buf_sz, "%c", (char)val);
    } else if (val == '\0') {
        snprintf(buf, buf_sz, "\\0");
    } else if (val == '\n') {
        snprintf(buf, buf_sz, "\\n");
    } else if (val == '\r') {
        snprintf(buf, buf_sz, "\\r");
    } else if (val == '\t') {
        snprintf(buf, buf_sz, "\\t");
    } else {
        snprintf(buf, buf_sz, ".");
    }
}

void format_byte(uint8_t val, DecodeMode mode, char *buf, size_t buf_sz) {
    switch (mode) {
    case DECODE_ASCII:
        format_byte_ascii_label(val, buf, buf_sz);
        break;
    case DECODE_HEX:
        snprintf(buf, buf_sz, "%02X", val);
        break;
    case DECODE_BIN:
        format_byte_bin(val, buf, buf_sz);
        break;
    case DECODE_DEC:
        snprintf(buf, buf_sz, "%3u", (unsigned)val);
        break;
    default:
        snprintf(buf, buf_sz, "%02X", val);
        break;
    }
}

uint32_t calc_crc32(const uint8_t *data, uint32_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

uint16_t calc_sum16(const uint8_t *data, uint32_t len) {
    uint32_t s = 0;
    for (uint32_t i = 0; i < len; i++) {
        s += data[i];
    }
    return (uint16_t)(s & 0xFFFFu);
}

bool file_load_bin(const char *path, uint8_t *buf, uint32_t max_len, uint32_t *out_read) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(buf, 1, max_len, f);
    fclose(f);
    if (out_read) *out_read = (uint32_t)n;
    return true;
}

bool file_save_bin(const char *path, const uint8_t *buf, uint32_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    size_t n = fwrite(buf, 1, len, f);
    fclose(f);
    return n == len;
}

bool file_export_csv(const char *path, const uint8_t *buf, uint32_t len,
                     DecodeMode mode, bool detailed_rows) {
    FILE *f = fopen(path, "w");
    if (!f) return false;

    if (detailed_rows) {
        fprintf(f, "Offset,Hex,Dec,Bin,ASCII\n");
        for (uint32_t i = 0; i < len; i++) {
            uint8_t v = buf[i];
            char bin[12];
            format_byte_bin(v, bin, sizeof(bin));
            if (v == '"') {
                fprintf(f, "0x%06X,0x%02X,%u,%s,\"\"\"\"\n", i, v, (unsigned)v, bin);
            } else if (v >= 0x20 && v <= 0x7E) {
                fprintf(f, "0x%06X,0x%02X,%u,%s,\"%c\"\n", i, v, (unsigned)v, bin, (char)v);
            } else {
                char esc[8];
                format_byte_ascii_label(v, esc, sizeof(esc));
                fprintf(f, "0x%06X,0x%02X,%u,%s,\"%s\"\n", i, v, (unsigned)v, bin, esc);
            }
        }
    } else {
        fprintf(f, "Offset");
        for (int c = 0; c < 16; c++) {
            fprintf(f, ",+%X", c);
        }
        fprintf(f, "\n");

        for (uint32_t row = 0; row < len; row += 16) {
            fprintf(f, "0x%06X", row);
            for (uint32_t c = 0; c < 16 && (row + c) < len; c++) {
                uint8_t v = buf[row + c];
                if (mode == DECODE_HEX) {
                    fprintf(f, ",0x%02X", v);
                } else if (mode == DECODE_DEC) {
                    fprintf(f, ",%u", (unsigned)v);
                } else if (mode == DECODE_BIN) {
                    char bin[12];
                    format_byte_bin(v, bin, sizeof(bin));
                    fprintf(f, ",%s", bin);
                } else {
                    if (v == '"') {
                        fprintf(f, ",\"\"\"\"");
                    } else if (v >= 0x20 && v <= 0x7E) {
                        fprintf(f, ",\"%c\"", (char)v);
                    } else {
                        fprintf(f, ",0x%02X", v);
                    }
                }
            }
            fprintf(f, "\n");
        }
    }

    fclose(f);
    return true;
}

static bool parse_byte_token(const char *tok, uint8_t *out_val) {
    while (*tok && isspace((unsigned char)*tok)) tok++;
    if (*tok == '\0') return false;

    if (*tok == '"') {
        tok++;
        if (*tok == '\0') return false;
        if (tok[0] == '\\' && tok[1] != '\0') {
            if (tok[1] == '0') { *out_val = 0; return true; }
            if (tok[1] == 'n') { *out_val = '\n'; return true; }
            if (tok[1] == 'r') { *out_val = '\r'; return true; }
            if (tok[1] == 't') { *out_val = '\t'; return true; }
        }
        if (tok[1] == '"' || tok[1] == '\0') {
            *out_val = (uint8_t)tok[0];
            return true;
        }
        return false;
    }

    if (tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X')) {
        char *end = NULL;
        unsigned long v = strtoul(tok + 2, &end, 16);
        if (end != tok + 2 && v <= 255ul) {
            *out_val = (uint8_t)v;
            return true;
        }
        return false;
    }

    if (tok[0] == '0' && (tok[1] == 'b' || tok[1] == 'B')) {
        char *end = NULL;
        unsigned long v = strtoul(tok + 2, &end, 2);
        if (end != tok + 2 && v <= 255ul) {
            *out_val = (uint8_t)v;
            return true;
        }
        return false;
    }
    size_t len = 0;
    bool all01 = true;
    while (tok[len] && !isspace((unsigned char)tok[len])) {
        if (tok[len] != '0' && tok[len] != '1') all01 = false;
        len++;
    }
    if (all01 && len == 8) {
        uint8_t v = 0;
        for (int i = 0; i < 8; i++) {
            v = (uint8_t)((v << 1) | (tok[i] == '1' ? 1u : 0u));
        }
        *out_val = v;
        return true;
    }

    if (isdigit((unsigned char)tok[0])) {
        char *end = NULL;
        unsigned long v = strtoul(tok, &end, 10);
        if (end != tok && (*end == '\0' || isspace((unsigned char)*end)) && v <= 255ul) {
            *out_val = (uint8_t)v;
            return true;
        }
    }

    if (len == 2 && isxdigit((unsigned char)tok[0]) && isxdigit((unsigned char)tok[1])) {
        unsigned long v = strtoul(tok, NULL, 16);
        if (v <= 255ul) {
            *out_val = (uint8_t)v;
            return true;
        }
    }

    return false;
}

bool file_import_csv(const char *path, uint8_t *buf, uint32_t max_len, uint32_t *out_loaded) {
    FILE *f = fopen(path, "r");
    if (!f) return false;

    char line[1024];
    bool detailed_mode = false;
    bool saw_header = false;
    uint32_t count = 0;

    while (fgets(line, sizeof(line), f)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) {
            line[--l] = '\0';
        }
        if (l == 0) continue;

        if (!saw_header && strncasecmp(line, "Offset,Hex,Dec,Bin", 18) == 0) {
            detailed_mode = true;
            saw_header = true;
            continue;
        }
        if (!saw_header && strncasecmp(line, "Offset,", 7) == 0) {
            detailed_mode = false;
            saw_header = true;
            continue;
        }
        saw_header = true;

        char *cols[32];
        int ncols = 0;
        char *p = line;
        while (*p && ncols < 32) {
            cols[ncols++] = p;
            bool in_q = false;
            while (*p) {
                if (*p == '"') in_q = !in_q;
                else if (*p == ',' && !in_q) {
                    *p = '\0';
                    p++;
                    break;
                }
                p++;
            }
        }

        if (detailed_mode) {
            if (ncols >= 2) {
                uint8_t val = 0;
                if (parse_byte_token(cols[1], &val) || (ncols >= 3 && parse_byte_token(cols[2], &val))) {
                    unsigned long off = count;
                    if (cols[0][0] == '0' && (cols[0][1] == 'x' || cols[0][1] == 'X')) {
                        off = strtoul(cols[0] + 2, NULL, 16);
                    }
                    if (off < max_len) {
                        buf[off] = val;
                        if ((uint32_t)(off + 1) > count) count = (uint32_t)(off + 1);
                    }
                }
            }
        } else {
            int start_col = 0;
            if (ncols > 2 && cols[0][0] == '0' && (cols[0][1] == 'x' || cols[0][1] == 'X') && strlen(cols[0]) >= 5) {
                start_col = 1;
            }
            for (int c = start_col; c < ncols && count < max_len; c++) {
                uint8_t val = 0;
                if (parse_byte_token(cols[c], &val)) {
                    buf[count++] = val;
                }
            }
        }
    }

    fclose(f);
    if (out_loaded) *out_loaded = count;
    return count > 0;
}

void fill_demo_buffer(uint8_t *buf, uint32_t len, const EepromChip *chip) {
    memset(buf, 0xFF, len);

    const char *header = "ATTINY85-EEPROM\0";
    if (len >= 16) memcpy(buf, header, 16);

    char info[128];
    snprintf(info, sizeof(info),
             "Chip=%s;Bus=%s;Size=%u;\nMarcosLab Digispark CH341-Style Dual I2C+SPI!\n",
             chip->name, chip->bus == BUS_SPI ? "SPI-3W" : "I2C", (unsigned)chip->size_bytes);
    size_t ilen = strlen(info);
    if (len > 16 + ilen) {
        memcpy(buf + 16, info, ilen);
    }

    if (len >= 0xC0) {
        for (uint32_t i = 0; i < 32; i++) {
            buf[0x80 + i] = (uint8_t)(i * 8u);
        }
        buf[0xA0] = 0xAA; buf[0xA1] = 0x55; buf[0xA2] = 0x0F; buf[0xA3] = 0xF0;
        buf[0xA4] = 0x00; buf[0xA5] = 0x01; buf[0xA6] = 0x7F; buf[0xA7] = 0x80;
        memcpy(buf + 0xA8, "CRC_OK!", 7);
        buf[0xAF] = 0x00;
    }
}
