/*
 * ATtiny85 Digispark Dual I2C + SPI EEPROM / Flash Programmer - SDL3 GUI (Pure C)
 *
 * Supports:
 *   - I2C 24C01..24C512 EEPROMs (P0=SDA, P2=SCL, P1=LED)
 *   - 3-Wire Open-Drain SPI 25xxx EEPROMs & NOR Flash (MX25L4005, W25Qxx, GD25Qxx)
 *   - 4 View Modes: Hex Editor, Modo Texto, Modo CSV (Detalhado/Matriz), Array em Celulas
 *   - 4 Decode Formats: ASCII, HEX, BIN, DEC + Interactive 8-bit toggles in Inspector
 */

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../common/protocol.h"
#include "chips.h"
#include "ui.h"
#include "usb_dev.h"

#define LOG_MAX_ENTRIES 32
#define LOG_LINE_LEN    120

typedef enum {
    VIEW_HEX   = 0,
    VIEW_TEXT  = 1,
    VIEW_CSV   = 2,
    VIEW_CELLS = 3
} ViewMode;

typedef enum {
    JOB_NONE = 0,
    JOB_SCAN_I2C,
    JOB_DETECT_SPI,
    JOB_READ,
    JOB_WRITE,
    JOB_VERIFY,
    JOB_BLANK,
    JOB_ERASE_CHIP
} JobType;

typedef enum {
    DIALOG_NONE = 0,
    DIALOG_OPEN_BIN,
    DIALOG_SAVE_BIN,
    DIALOG_IMPORT_CSV,
    DIALOG_EXPORT_CSV
} DialogAction;

typedef struct {
    char      text[LOG_LINE_LEN];
    SDL_Color color;
} LogEntry;

typedef struct {
    SDL_Window   *window;
    SDL_Renderer *ren;
    UiCtx        *ui;
    UsbDev       *usb;
    UsbDeviceInfo dev_info;
    bool          connected;
    uint8_t       led_state;

    /* Bus & Chip selection */
    BusMode       bus_mode;
    int           chip_idx;
    uint8_t       i2c_addr;
    uint8_t       scanned_addrs[16];
    int           scanned_count;
    bool          has_jedec;
    SpiJedecInfo  last_jedec;

    /* Dynamically sized working buffers (128 B .. 16 MB) */
    uint8_t      *buf;
    uint8_t      *modified;
    uint8_t      *mismatch;
    uint32_t      buf_size;
    uint32_t      modified_count;
    uint32_t      mismatch_count;
    uint32_t      crc32;
    uint16_t      sum16;
    bool          stats_dirty;

    /* View & Decode modes */
    ViewMode      view_mode;
    DecodeMode    decode_mode;
    bool          csv_detailed;
    bool          hex_edit_ascii;

    /* Navigation & Scrolling */
    uint32_t      selected;
    float         scroll_row;
    float         max_scroll_row;
    bool          dragging_scroll;
    float         drag_scroll_offset;

    /* Inline keyboard edit buffer */
    char          edit_buf[12];
    int           edit_len;

    /* Background worker state */
    SDL_Mutex    *job_mutex;
    SDL_Thread   *job_thread;
    JobType       job_type;
    bool          job_running;
    bool          job_cancel;
    bool          job_finished_flag;
    bool          job_ok;
    uint32_t      job_done;
    uint32_t      job_total;
    uint32_t      job_metric;
    uint64_t      job_start_ms;
    char          job_msg[160];
    uint8_t      *job_buf;
    uint8_t      *job_mismatch;
    uint32_t      job_buf_size;
    uint8_t       job_scan_addrs[16];
    int           job_scan_count;
    SpiJedecInfo  job_jedec;
    const EepromChip *job_chip;
    uint8_t       job_i2c_addr;

    /* File dialog handoff */
    SDL_Mutex    *dlg_mutex;
    DialogAction  dlg_pending_action;
    char          dlg_pending_path[1024];

    /* Activity log */
    LogEntry      logs[LOG_MAX_ENTRIES];
    int           log_count;
    char          status_line[160];
} AppState;

static void app_log(AppState *app, SDL_Color col, const char *fmt, ...) {
    char msg[LOG_LINE_LEN];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    time_t now = time(NULL);
    struct tm *tmv = localtime(&now);
    char stamped[LOG_LINE_LEN];
    if (tmv) {
        snprintf(stamped, sizeof(stamped), "%02d:%02d:%02d %.108s",
                 tmv->tm_hour, tmv->tm_min, tmv->tm_sec, msg);
    } else {
        snprintf(stamped, sizeof(stamped), "%s", msg);
    }

    if (app->log_count < LOG_MAX_ENTRIES) {
        snprintf(app->logs[app->log_count].text, LOG_LINE_LEN, "%s", stamped);
        app->logs[app->log_count].color = col;
        app->log_count++;
    } else {
        memmove(&app->logs[0], &app->logs[1], sizeof(LogEntry) * (LOG_MAX_ENTRIES - 1));
        snprintf(app->logs[LOG_MAX_ENTRIES - 1].text, LOG_LINE_LEN, "%s", stamped);
        app->logs[LOG_MAX_ENTRIES - 1].color = col;
    }
    snprintf(app->status_line, sizeof(app->status_line), "%s", msg);
}

static bool app_resize_buffers(AppState *app, uint32_t new_size, bool preserve) {
    if (new_size == 0) new_size = 256;
    if (app->buf && app->buf_size == new_size) return true;

    uint8_t *nbuf = (uint8_t *)malloc(new_size);
    uint8_t *nmod = (uint8_t *)calloc(new_size, 1);
    uint8_t *nmis = (uint8_t *)calloc(new_size, 1);
    if (!nbuf || !nmod || !nmis) {
        free(nbuf); free(nmod); free(nmis);
        return false;
    }
    memset(nbuf, 0xFF, new_size);

    if (preserve && app->buf) {
        uint32_t copy_n = (app->buf_size < new_size) ? app->buf_size : new_size;
        memcpy(nbuf, app->buf, copy_n);
        memcpy(nmod, app->modified, copy_n);
    }

    free(app->buf);
    free(app->modified);
    free(app->mismatch);
    app->buf = nbuf;
    app->modified = nmod;
    app->mismatch = nmis;
    app->buf_size = new_size;
    if (app->selected >= new_size) app->selected = 0;
    app->scroll_row = 0.0f;
    app->stats_dirty = true;
    return true;
}

static void app_select_chip(AppState *app, int new_idx, bool log_it) {
    const EepromChip *chip = chip_get(new_idx);
    app->chip_idx = new_idx;
    app->bus_mode = chip->bus;
    app_resize_buffers(app, chip->size_bytes, false);
    if (log_it) {
        char sz[24];
        format_size_human(chip->size_bytes, sz, sizeof(sz));
        app_log(app, COL_ACCENT, "Chip: %s (%s, %s%s)",
                chip->name, sz, chip->bus == BUS_SPI ? "SPI" : "I2C",
                chip->voltage_3v3 ? ", 3.3V!" : "");
    }
}

static void app_recalc_stats(AppState *app) {
    if (!app->buf || app->buf_size == 0) return;
    app->crc32 = calc_crc32(app->buf, app->buf_size);
    app->sum16 = calc_sum16(app->buf, app->buf_size);

    uint32_t mod = 0, mism = 0;
    for (uint32_t i = 0; i < app->buf_size; i++) {
        if (app->modified[i]) mod++;
        if (app->mismatch[i]) mism++;
    }
    app->modified_count = mod;
    app->mismatch_count = mism;
    app->stats_dirty = false;
}

static void app_set_byte(AppState *app, uint32_t idx, uint8_t val) {
    if (!app->buf || idx >= app->buf_size) return;
    if (app->buf[idx] != val) {
        app->buf[idx] = val;
        app->modified[idx] = 1;
        app->mismatch[idx] = 0;
        app->stats_dirty = true;
    }
}

static void app_clear_edit(AppState *app) {
    app->edit_len = 0;
    app->edit_buf[0] = '\0';
}

static uint32_t view_bytes_per_row(const AppState *app) {
    switch (app->view_mode) {
    case VIEW_HEX:   return 16u;
    case VIEW_TEXT:
        if (app->decode_mode == DECODE_ASCII) return 48u;
        if (app->decode_mode == DECODE_BIN)   return 8u;
        return 16u;
    case VIEW_CSV:   return app->csv_detailed ? 1u : 16u;
    case VIEW_CELLS: return (app->decode_mode == DECODE_BIN) ? 8u : 16u;
    default:         return 16u;
    }
}

static void app_ensure_selected_visible(AppState *app, float visible_rows) {
    uint32_t bpr = view_bytes_per_row(app);
    float sel_row = (float)(app->selected / bpr);
    if (sel_row < app->scroll_row) {
        app->scroll_row = sel_row;
    } else if (sel_row >= app->scroll_row + visible_rows - 1.0f) {
        app->scroll_row = sel_row - visible_rows + 1.0f;
    }
    if (app->scroll_row < 0.0f) app->scroll_row = 0.0f;
    if (app->scroll_row > app->max_scroll_row) app->scroll_row = app->max_scroll_row;
}

/* ==================== USB Connection & Worker Thread ==================== */

static void app_try_connect(AppState *app, bool quiet_fail) {
    char err[128] = {0};
    if (usb_dev_open(app->usb, &app->dev_info, err, sizeof(err))) {
        app->connected = true;
        app->led_state = 0;
        bool has_spi = (app->dev_info.features & FEAT_SPI_25XXX) != 0;
        app_log(app, COL_GREEN, "Conectado: ATtiny85 v%u.%u (%s, chunk %uB)",
                app->dev_info.ver_major, app->dev_info.ver_minor,
                has_spi ? "I2C+SPI" : "I2C", app->dev_info.max_chunk);
    } else {
        app->connected = false;
        if (!quiet_fail) {
            app_log(app, COL_AMBER, "%s", err);
        } else {
            snprintf(app->status_line, sizeof(app->status_line), "%s", err);
        }
    }
}

static bool worker_progress_cb(uint32_t done, uint32_t total, void *userdata) {
    AppState *app = (AppState *)userdata;
    SDL_LockMutex(app->job_mutex);
    app->job_done = done;
    app->job_total = total;
    bool keep_going = !app->job_cancel;
    SDL_UnlockMutex(app->job_mutex);
    return keep_going;
}

static int SDLCALL worker_thread_fn(void *userdata) {
    AppState *app = (AppState *)userdata;
    char err[140] = {0};
    bool ok = false;
    uint32_t metric = 0;

    switch (app->job_type) {
    case JOB_SCAN_I2C:
        ok = usb_dev_scan(app->usb, app->job_scan_addrs, 16, &app->job_scan_count, err, sizeof(err));
        metric = (uint32_t)app->job_scan_count;
        break;

    case JOB_DETECT_SPI:
        ok = usb_dev_spi_detect(app->usb, &app->job_jedec, err, sizeof(err));
        break;

    case JOB_READ:
        ok = usb_dev_read_chip(app->usb, app->job_chip, app->job_i2c_addr,
                               app->job_buf, worker_progress_cb, app, err, sizeof(err));
        break;

    case JOB_WRITE:
        ok = usb_dev_write_chip(app->usb, app->job_chip, app->job_i2c_addr,
                                app->job_buf, worker_progress_cb, app, err, sizeof(err));
        break;

    case JOB_ERASE_CHIP:
        ok = usb_dev_erase_chip(app->usb, app->job_chip, app->job_i2c_addr,
                                worker_progress_cb, app, err, sizeof(err));
        break;

    case JOB_VERIFY:
        memset(app->job_mismatch, 0, app->job_buf_size);
        ok = usb_dev_verify_chip(app->usb, app->job_chip, app->job_i2c_addr,
                                 app->job_buf, app->job_mismatch, &metric,
                                 worker_progress_cb, app, err, sizeof(err));
        break;

    case JOB_BLANK:
        ok = usb_dev_blank_check(app->usb, app->job_chip, app->job_i2c_addr,
                                 &metric, worker_progress_cb, app, err, sizeof(err));
        break;

    default:
        break;
    }

    SDL_LockMutex(app->job_mutex);
    app->job_ok = ok;
    app->job_metric = metric;
    snprintf(app->job_msg, sizeof(app->job_msg), "%s", err);
    app->job_finished_flag = true;
    SDL_UnlockMutex(app->job_mutex);
    return 0;
}

static void app_start_job(AppState *app, JobType type) {
    if (app->job_running) return;
    if (!app->connected) {
        app_try_connect(app, false);
        if (!app->connected) return;
    }

    const EepromChip *chip = chip_get(app->chip_idx);
    uint32_t sz = chip->size_bytes;

    /* Allocate/resize worker staging buffers when needed */
    if (type == JOB_READ || type == JOB_WRITE || type == JOB_VERIFY) {
        if (app->job_buf_size != sz) {
            free(app->job_buf);
            free(app->job_mismatch);
            app->job_buf = (uint8_t *)malloc(sz);
            app->job_mismatch = (uint8_t *)calloc(sz, 1);
            if (!app->job_buf || !app->job_mismatch) {
                free(app->job_buf); free(app->job_mismatch);
                app->job_buf = NULL; app->job_mismatch = NULL;
                app->job_buf_size = 0;
                app_log(app, COL_RED, "Memoria insuficiente para buffer de %u B", sz);
                return;
            }
            app->job_buf_size = sz;
        }
        if (type == JOB_WRITE || type == JOB_VERIFY) {
            memcpy(app->job_buf, app->buf, sz);
        }
    }

    app->job_type = type;
    app->job_chip = chip;
    app->job_i2c_addr = app->i2c_addr;
    app->job_running = true;
    app->job_cancel = false;
    app->job_finished_flag = false;
    app->job_ok = false;
    app->job_done = 0;
    app->job_total = (type == JOB_SCAN_I2C) ? 112u : (type == JOB_DETECT_SPI ? 1u : sz);
    app->job_metric = 0;
    app->job_msg[0] = '\0';
    app->job_start_ms = SDL_GetTicks();

    app->job_thread = SDL_CreateThread(worker_thread_fn, "eeprom_worker", app);
    if (!app->job_thread) {
        app->job_running = false;
        app_log(app, COL_RED, "Falha ao iniciar thread USB");
    }
}

static void app_poll_job(AppState *app) {
    if (!app->job_running) return;

    SDL_LockMutex(app->job_mutex);
    bool finished = app->job_finished_flag;
    SDL_UnlockMutex(app->job_mutex);
    if (!finished) return;

    SDL_WaitThread(app->job_thread, NULL);
    app->job_thread = NULL;
    app->job_running = false;
    app->connected = usb_dev_is_connected(app->usb);

    double elapsed_s = (double)(SDL_GetTicks() - app->job_start_ms) / 1000.0;
    const EepromChip *chip = app->job_chip;

    if (!app->job_ok) {
        app_log(app, COL_RED, "Erro: %s", app->job_msg[0] ? app->job_msg : "operacao falhou");
        return;
    }

    switch (app->job_type) {
    case JOB_SCAN_I2C:
        app->scanned_count = app->job_scan_count;
        memcpy(app->scanned_addrs, app->job_scan_addrs, sizeof(app->scanned_addrs));
        if (app->scanned_count == 0) {
            app_log(app, COL_AMBER, "Scan I2C: nenhum dispositivo (verifique P0/P2 e pull-ups)");
        } else {
            char list[80] = {0};
            for (int i = 0; i < app->scanned_count; i++) {
                char item[10];
                snprintf(item, sizeof(item), "%s0x%02X", i ? ", " : "", app->scanned_addrs[i]);
                strncat(list, item, sizeof(list) - strlen(list) - 1);
                if (app->scanned_addrs[i] >= 0x50 && app->scanned_addrs[i] <= 0x57 && i == 0) {
                    app->i2c_addr = app->scanned_addrs[i];
                }
            }
            app_log(app, COL_GREEN, "Scan I2C OK (%d disp.): %s", app->scanned_count, list);
        }
        break;

    case JOB_DETECT_SPI: {
        app->has_jedec = true;
        app->last_jedec = app->job_jedec;
        uint8_t m = app->last_jedec.mfr;
        uint8_t t = app->last_jedec.type;
        uint8_t c = app->last_jedec.cap;
        uint8_t sr = app->last_jedec.status_reg;
        if ((m == 0xFF && t == 0xFF && c == 0xFF) || (m == 0x00 && t == 0x00 && c == 0x00)) {
            app_log(app, COL_AMBER, "JEDEC ID=%02X %02X %02X: nenhum chip SPI detectado (cheque 3.3V/fios)", m, t, c);
        } else {
            int found = chip_find_by_jedec(m, t, c);
            if (found >= 0) {
                app_select_chip(app, found, false);
                app_log(app, COL_GREEN, "SPI Detectado: %s (%s) ID=%02X %02X %02X SR=0x%02X",
                        chip_get(found)->name, chip_jedec_vendor_name(m), m, t, c, sr);
            } else {
                app_log(app, COL_ACCENT, "SPI ID=%02X %02X %02X (%s) SR=0x%02X (selecione chip manualmente)",
                        m, t, c, chip_jedec_vendor_name(m), sr);
            }
        }
        break;
    }

    case JOB_READ:
        if (app->buf_size == app->job_buf_size) {
            memcpy(app->buf, app->job_buf, app->buf_size);
            memset(app->modified, 0, app->buf_size);
            memset(app->mismatch, 0, app->buf_size);
            app->stats_dirty = true;
        }
        app_log(app, COL_GREEN, "Leitura %s (%u B) concluida em %.2fs",
                chip->name, chip->size_bytes, elapsed_s);
        break;

    case JOB_WRITE:
        memset(app->modified, 0, app->buf_size);
        memset(app->mismatch, 0, app->buf_size);
        app->stats_dirty = true;
        app_log(app, COL_GREEN, "Gravacao %s (%u B) concluida em %.2fs",
                chip->name, chip->size_bytes, elapsed_s);
        break;

    case JOB_ERASE_CHIP:
        memset(app->buf, 0xFF, app->buf_size);
        memset(app->modified, 0, app->buf_size);
        memset(app->mismatch, 0, app->buf_size);
        app->stats_dirty = true;
        app_log(app, COL_GREEN, "Chip %s apagado (0xFF) em %.2fs", chip->name, elapsed_s);
        break;

    case JOB_VERIFY:
        if (app->buf_size == app->job_buf_size) {
            memcpy(app->mismatch, app->job_mismatch, app->buf_size);
            app->stats_dirty = true;
        }
        if (app->job_metric == 0) {
            app_log(app, COL_GREEN, "Verify OK! %s identico ao buffer (%.2fs)", chip->name, elapsed_s);
        } else {
            app_log(app, COL_RED, "Verify FALHOU: %u bytes diferentes (em vermelho)", app->job_metric);
        }
        break;

    case JOB_BLANK:
        if (app->job_metric == 0) {
            app_log(app, COL_GREEN, "Blank Check OK: %s totalmente limpo (0xFF)", chip->name);
        } else {
            app_log(app, COL_AMBER, "Blank Check: %u bytes diferentes de 0xFF", app->job_metric);
        }
        break;

    default:
        break;
    }
}

/* ==================== Native SDL3 File Dialogs ==================== */

typedef struct {
    AppState    *app;
    DialogAction action;
} DialogCtx;

static void SDLCALL file_dialog_cb(void *userdata, const char *const *filelist, int filter) {
    (void)filter;
    DialogCtx *dctx = (DialogCtx *)userdata;
    if (!dctx) return;

    if (filelist && filelist[0] && filelist[0][0]) {
        SDL_LockMutex(dctx->app->dlg_mutex);
        dctx->app->dlg_pending_action = dctx->action;
        snprintf(dctx->app->dlg_pending_path, sizeof(dctx->app->dlg_pending_path), "%s", filelist[0]);
        SDL_UnlockMutex(dctx->app->dlg_mutex);
    }
    free(dctx);
}

static void open_file_dialog(AppState *app, DialogAction action) {
    static const SDL_DialogFileFilter bin_filters[] = {
        { "Binary Dump (*.bin, *.rom, *.eep)", "bin;rom;eep" },
        { "All files", "*" }
    };
    static const SDL_DialogFileFilter csv_filters[] = {
        { "CSV Spreadsheet (*.csv)", "csv" },
        { "All files", "*" }
    };

    DialogCtx *dctx = (DialogCtx *)malloc(sizeof(DialogCtx));
    if (!dctx) return;
    dctx->app = app;
    dctx->action = action;

    if (action == DIALOG_OPEN_BIN) {
        SDL_ShowOpenFileDialog(file_dialog_cb, dctx, app->window, bin_filters, 2, NULL, false);
    } else if (action == DIALOG_SAVE_BIN) {
        SDL_ShowSaveFileDialog(file_dialog_cb, dctx, app->window, bin_filters, 2, "dump.bin");
    } else if (action == DIALOG_IMPORT_CSV) {
        SDL_ShowOpenFileDialog(file_dialog_cb, dctx, app->window, csv_filters, 2, NULL, false);
    } else if (action == DIALOG_EXPORT_CSV) {
        SDL_ShowSaveFileDialog(file_dialog_cb, dctx, app->window, csv_filters, 2, "dump.csv");
    } else {
        free(dctx);
    }
}

static void app_poll_dialog(AppState *app) {
    DialogAction act = DIALOG_NONE;
    char path[1024] = {0};

    SDL_LockMutex(app->dlg_mutex);
    if (app->dlg_pending_action != DIALOG_NONE) {
        act = app->dlg_pending_action;
        snprintf(path, sizeof(path), "%s", app->dlg_pending_path);
        app->dlg_pending_action = DIALOG_NONE;
        app->dlg_pending_path[0] = '\0';
    }
    SDL_UnlockMutex(app->dlg_mutex);

    if (act == DIALOG_NONE) return;

    if (act == DIALOG_OPEN_BIN) {
        uint32_t n = 0;
        memset(app->buf, 0xFF, app->buf_size);
        if (file_load_bin(path, app->buf, app->buf_size, &n)) {
            memset(app->modified, 0, app->buf_size);
            memset(app->mismatch, 0, app->buf_size);
            app->stats_dirty = true;
            app_log(app, COL_GREEN, "Arquivo BIN carregado (%u B): %s", n, path);
        } else {
            app_log(app, COL_RED, "Falha ao abrir BIN: %s", path);
        }
    } else if (act == DIALOG_SAVE_BIN) {
        if (file_save_bin(path, app->buf, app->buf_size)) {
            app_log(app, COL_GREEN, "BIN salvo (%u B): %s", app->buf_size, path);
        } else {
            app_log(app, COL_RED, "Falha ao salvar BIN: %s", path);
        }
    } else if (act == DIALOG_EXPORT_CSV) {
        if (file_export_csv(path, app->buf, app->buf_size, app->decode_mode, app->csv_detailed)) {
            app_log(app, COL_GREEN, "CSV exportado: %s", path);
        } else {
            app_log(app, COL_RED, "Falha ao exportar CSV: %s", path);
        }
    } else if (act == DIALOG_IMPORT_CSV) {
        uint32_t n = 0;
        if (file_import_csv(path, app->buf, app->buf_size, &n)) {
            memset(app->modified, 1, n);
            memset(app->mismatch, 0, app->buf_size);
            app->stats_dirty = true;
            app_log(app, COL_GREEN, "CSV importado (%u bytes): %s", n, path);
        } else {
            app_log(app, COL_RED, "Falha ao importar CSV: %s", path);
        }
    }
}

/* ==================== Clipboard Helpers ==================== */

static void copy_active_view_to_clipboard(AppState *app) {
    uint32_t n = app->buf_size;
    /* Cap clipboard copy at 64 KB to keep clipboard snappy on large 512KB-16MB SPI flashes */
    if (n > 65536u) n = 65536u;
    size_t cap = (size_t)n * 38 + 1024;
    if (cap > 4 * 1024 * 1024) cap = 4 * 1024 * 1024;
    char *out = (char *)malloc(cap);
    if (!out) return;

    size_t pos = 0;
    if (app->view_mode == VIEW_CSV) {
        if (app->csv_detailed) {
            pos += (size_t)snprintf(out + pos, cap - pos, "Offset,Hex,Dec,Bin,ASCII\n");
            for (uint32_t i = 0; i < n && pos + 64 < cap; i++) {
                uint8_t v = app->buf[i];
                char bin[12], asc[8];
                format_byte_bin(v, bin, sizeof(bin));
                format_byte_ascii_label(v, asc, sizeof(asc));
                pos += (size_t)snprintf(out + pos, cap - pos, "0x%06X,0x%02X,%u,%s,\"%s\"\n",
                                        i, v, (unsigned)v, bin, asc);
            }
        } else {
            pos += (size_t)snprintf(out + pos, cap - pos,
                                    "Offset,+0,+1,+2,+3,+4,+5,+6,+7,+8,+9,+A,+B,+C,+D,+E,+F\n");
            for (uint32_t row = 0; row < n && pos + 200 < cap; row += 16) {
                pos += (size_t)snprintf(out + pos, cap - pos, "0x%06X", row);
                for (uint32_t c = 0; c < 16 && row + c < n && pos + 24 < cap; c++) {
                    char tok[16];
                    format_byte(app->buf[row + c], app->decode_mode, tok, sizeof(tok));
                    pos += (size_t)snprintf(out + pos, cap - pos, ",%s", tok);
                }
                pos += (size_t)snprintf(out + pos, cap - pos, "\n");
            }
        }
    } else {
        for (uint32_t i = 0; i < n && pos + 16 < cap; i++) {
            uint8_t v = app->buf[i];
            if (app->decode_mode == DECODE_ASCII) {
                out[pos++] = (v >= 0x20 && v <= 0x7E) ? (char)v : (v == '\n' ? '\n' : '.');
            } else {
                char tok[16];
                format_byte(v, app->decode_mode, tok, sizeof(tok));
                pos += (size_t)snprintf(out + pos, cap - pos, "%s%c",
                                        tok, ((i + 1) % 16 == 0) ? '\n' : ' ');
            }
        }
        out[pos] = '\0';
    }

    SDL_SetClipboardText(out);
    free(out);
    app_log(app, COL_ACCENT, "Copiado para area de transferencia (%u B)", n);
}

/* ==================== Keyboard & In-Place Editing ==================== */

static void commit_edit_buffer(AppState *app, bool advance) {
    if (app->edit_len <= 0) return;

    DecodeMode eff = (app->view_mode == VIEW_HEX)
        ? (app->hex_edit_ascii ? DECODE_ASCII : DECODE_HEX)
        : app->decode_mode;

    unsigned long val = 0;
    bool valid = false;
    if (eff == DECODE_HEX)      { val = strtoul(app->edit_buf, NULL, 16); valid = (val <= 255ul); }
    else if (eff == DECODE_DEC) { val = strtoul(app->edit_buf, NULL, 10); valid = (val <= 255ul); }
    else if (eff == DECODE_BIN) { val = strtoul(app->edit_buf, NULL, 2);  valid = (val <= 255ul); }

    if (valid) {
        app_set_byte(app, app->selected, (uint8_t)val);
        if (advance && app->selected + 1 < app->buf_size) app->selected++;
    }
    app_clear_edit(app);
}

static void handle_text_input(AppState *app, const char *text) {
    if (!text || !text[0] || app->job_running) return;
    unsigned char ch = (unsigned char)text[0];

    DecodeMode eff = (app->view_mode == VIEW_HEX)
        ? (app->hex_edit_ascii ? DECODE_ASCII : DECODE_HEX)
        : app->decode_mode;

    if (eff == DECODE_ASCII) {
        if (ch >= 0x20 && ch <= 0x7E) {
            app_set_byte(app, app->selected, (uint8_t)ch);
            if (app->selected + 1 < app->buf_size) app->selected++;
        }
        return;
    }

    if (eff == DECODE_HEX) {
        if (isxdigit(ch)) {
            if (app->edit_len < 2) {
                app->edit_buf[app->edit_len++] = (char)toupper(ch);
                app->edit_buf[app->edit_len] = '\0';
            }
            if (app->edit_len == 2) commit_edit_buffer(app, true);
        }
    } else if (eff == DECODE_DEC) {
        if (isdigit(ch)) {
            if (app->edit_len < 3) {
                app->edit_buf[app->edit_len++] = (char)ch;
                app->edit_buf[app->edit_len] = '\0';
            }
            unsigned long v = strtoul(app->edit_buf, NULL, 10);
            if (v > 255ul) {
                app->edit_buf[0] = (char)ch;
                app->edit_buf[1] = '\0';
                app->edit_len = 1;
            } else if (app->edit_len == 3) {
                commit_edit_buffer(app, true);
            }
        }
    } else if (eff == DECODE_BIN) {
        if (ch == '0' || ch == '1') {
            if (app->edit_len < 8) {
                app->edit_buf[app->edit_len++] = (char)ch;
                app->edit_buf[app->edit_len] = '\0';
            }
            if (app->edit_len == 8) commit_edit_buffer(app, true);
        }
    }
}

static void handle_keydown(AppState *app, SDL_Keycode key) {
    uint32_t bpr = view_bytes_per_row(app);

    if (key == SDLK_F1) { app->view_mode = VIEW_HEX;   app_clear_edit(app); return; }
    if (key == SDLK_F2) { app->view_mode = VIEW_TEXT;  app_clear_edit(app); return; }
    if (key == SDLK_F3) { app->view_mode = VIEW_CSV;   app_clear_edit(app); return; }
    if (key == SDLK_F4) { app->view_mode = VIEW_CELLS; app_clear_edit(app); return; }
    if (key == SDLK_F5) { app->decode_mode = DECODE_ASCII; app_clear_edit(app); return; }
    if (key == SDLK_F6) { app->decode_mode = DECODE_HEX;   app_clear_edit(app); return; }
    if (key == SDLK_F7) { app->decode_mode = DECODE_BIN;   app_clear_edit(app); return; }
    if (key == SDLK_F8) { app->decode_mode = DECODE_DEC;   app_clear_edit(app); return; }

    if (key == SDLK_ESCAPE) { app_clear_edit(app); return; }
    if (key == SDLK_BACKSPACE) {
        if (app->edit_len > 0) app->edit_buf[--app->edit_len] = '\0';
        else if (app->selected > 0) app->selected--;
        return;
    }
    if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        if (app->edit_len > 0) commit_edit_buffer(app, true);
        else if (app->selected + 1 < app->buf_size) app->selected++;
        return;
    }
    if (key == SDLK_TAB) {
        if (app->view_mode == VIEW_HEX) {
            app->hex_edit_ascii = !app->hex_edit_ascii;
            app_clear_edit(app);
        } else {
            commit_edit_buffer(app, false);
            if (app->selected + 1 < app->buf_size) app->selected++;
        }
        return;
    }

    if (key == SDLK_LEFT) {
        commit_edit_buffer(app, false);
        if (app->selected > 0) app->selected--;
        app_ensure_selected_visible(app, 18.0f);
    } else if (key == SDLK_RIGHT) {
        commit_edit_buffer(app, false);
        if (app->selected + 1 < app->buf_size) app->selected++;
        app_ensure_selected_visible(app, 18.0f);
    } else if (key == SDLK_UP) {
        commit_edit_buffer(app, false);
        if (app->selected >= bpr) app->selected -= bpr;
        else app->selected = 0;
        app_ensure_selected_visible(app, 18.0f);
    } else if (key == SDLK_DOWN) {
        commit_edit_buffer(app, false);
        if (app->selected + bpr < app->buf_size) app->selected += bpr;
        else app->selected = app->buf_size - 1;
        app_ensure_selected_visible(app, 18.0f);
    } else if (key == SDLK_PAGEUP) {
        commit_edit_buffer(app, false);
        uint32_t jump = bpr * 12u;
        app->selected = (app->selected > jump) ? (app->selected - jump) : 0;
        app_ensure_selected_visible(app, 18.0f);
    } else if (key == SDLK_PAGEDOWN) {
        commit_edit_buffer(app, false);
        uint32_t jump = bpr * 12u;
        app->selected = (app->selected + jump < app->buf_size) ? (app->selected + jump) : (app->buf_size - 1);
        app_ensure_selected_visible(app, 18.0f);
    } else if (key == SDLK_HOME) {
        commit_edit_buffer(app, false);
        app->selected = 0;
        app->scroll_row = 0.0f;
    } else if (key == SDLK_END) {
        commit_edit_buffer(app, false);
        app->selected = app->buf_size - 1;
        app_ensure_selected_visible(app, 18.0f);
    }
}

/* ==================== Scrollbar & Cell Color Helpers ==================== */

static void draw_scrollbar(AppState *app, SDL_FRect track, float total_rows, float visible_rows,
                           float mx, float my, bool mouse_down, bool mouse_clicked) {
    UiCtx *ui = app->ui;
    ui_fill_rect(ui, track, COL_BG);
    ui_stroke_rect(ui, track, COL_BORDER);

    float max_scroll = total_rows - visible_rows;
    if (max_scroll < 0.0f) max_scroll = 0.0f;
    app->max_scroll_row = max_scroll;
    if (app->scroll_row > max_scroll) app->scroll_row = max_scroll;
    if (app->scroll_row < 0.0f) app->scroll_row = 0.0f;
    if (max_scroll <= 0.0f) return;

    float thumb_h = track.h * (visible_rows / total_rows);
    if (thumb_h < 28.0f) thumb_h = 28.0f;
    if (thumb_h > track.h) thumb_h = track.h;

    float frac = app->scroll_row / max_scroll;
    float thumb_y = track.y + frac * (track.h - thumb_h);
    SDL_FRect thumb = { track.x + 2.0f, thumb_y, track.w - 4.0f, thumb_h };

    bool hover = ui_point_in_rect(mx, my, thumb);
    if (mouse_clicked && hover) {
        app->dragging_scroll = true;
        app->drag_scroll_offset = my - thumb_y;
    } else if (mouse_clicked && ui_point_in_rect(mx, my, track)) {
        float click_frac = (my - track.y - thumb_h * 0.5f) / (track.h - thumb_h);
        if (click_frac < 0.0f) click_frac = 0.0f;
        if (click_frac > 1.0f) click_frac = 1.0f;
        app->scroll_row = click_frac * max_scroll;
    }

    if (!mouse_down) {
        app->dragging_scroll = false;
    } else if (app->dragging_scroll) {
        float new_y = my - app->drag_scroll_offset;
        float f = (new_y - track.y) / (track.h - thumb_h);
        if (f < 0.0f) f = 0.0f;
        if (f > 1.0f) f = 1.0f;
        app->scroll_row = f * max_scroll;
    }

    ui_fill_rect(ui, thumb, (app->dragging_scroll || hover) ? COL_ACCENT : COL_BTN_HOVER);
}

static SDL_Color byte_cell_bg(const AppState *app, uint32_t idx, bool is_sel, bool is_hover) {
    if (is_sel)             return COL_CELL_SEL;
    if (app->mismatch[idx]) return COL_CELL_ERR;
    if (app->modified[idx]) return COL_CELL_MOD;
    if (is_hover)           return COL_CELL_HOVER;
    uint8_t v = app->buf[idx];
    if (v >= 0x20 && v <= 0x7E) return COL_CELL_ASCII;
    return (idx % 2 == 0) ? COL_CELL : COL_CELL_ALT;
}

static SDL_Color byte_text_color(const AppState *app, uint32_t idx, bool is_sel) {
    if (is_sel)             return COL_TEXT;
    if (app->mismatch[idx]) return COL_RED;
    if (app->modified[idx]) return COL_AMBER;
    uint8_t v = app->buf[idx];
    if (v == 0xFF)          return COL_TEXT_MUTED;
    if (v == 0x00)          return COL_TEXT_DIM;
    if (v >= 0x20 && v <= 0x7E) return COL_GREEN;
    return COL_TEXT;
}

/* ==================== 4 Main View Renderers ==================== */

static void render_view_hex(AppState *app, SDL_FRect area, float mx, float my,
                            bool mouse_down, bool mouse_clicked) {
    UiCtx *ui = app->ui;
    uint32_t total_rows = (app->buf_size + 15u) / 16u;

    SDL_FRect hdr = { area.x, area.y, area.w - 14.0f, 28.0f };
    ui_fill_rect(ui, hdr, COL_HEADER);
    ui_hline(ui, area.x, area.x + area.w, area.y + 28.0f, COL_BORDER);

    float cw = ui_mono_char_w(ui, false);
    float lh = ui_mono_line_h(ui, false);
    float row_h = lh + 8.0f;
    float off_x = area.x + 12.0f;
    float hex_x = off_x + cw * 9.0f;
    float col_step = cw * 3.15f;
    float ascii_x = hex_x + col_step * 16.0f + 22.0f;

    ui_mono_text(ui, off_x, area.y + 6.0f, "OFFSET", COL_TEXT_DIM, false);
    for (int c = 0; c < 16; c++) {
        char hd[4];
        snprintf(hd, sizeof(hd), "%02X", c);
        float cx = hex_x + (float)c * col_step + (c >= 8 ? 10.0f : 0.0f);
        ui_mono_text(ui, cx, area.y + 6.0f, hd, COL_ACCENT, false);
    }
    ui_mono_text(ui, ascii_x, area.y + 6.0f, "ASCII (Tab=alternar)", COL_TEXT_DIM, false);

    SDL_FRect body = { area.x, area.y + 29.0f, area.w - 14.0f, area.h - 29.0f };
    float visible_rows = body.h / row_h;
    SDL_FRect sb = { area.x + area.w - 14.0f, body.y, 14.0f, body.h };
    draw_scrollbar(app, sb, (float)total_rows, visible_rows, mx, my, mouse_down, mouse_clicked);

    uint32_t first_row = (uint32_t)app->scroll_row;
    uint32_t max_vis = (uint32_t)ceilf(visible_rows) + 1u;

    SDL_Rect clip = { (int)body.x, (int)body.y, (int)body.w, (int)body.h };
    SDL_SetRenderClipRect(app->ren, &clip);

    for (uint32_t r = 0; r < max_vis; r++) {
        uint32_t row_idx = first_row + r;
        if (row_idx >= total_rows) break;
        float ry = body.y + (float)r * row_h;

        if (row_idx % 2 == 1) {
            ui_fill_rect(ui, (SDL_FRect){ body.x, ry, body.w, row_h }, COL_SURFACE);
        }

        char off_str[12];
        snprintf(off_str, sizeof(off_str), "%06X:", row_idx * 16u);
        ui_mono_text(ui, off_x, ry + 4.0f, off_str, COL_TEXT_DIM, false);

        for (uint32_t c = 0; c < 16; c++) {
            uint32_t idx = row_idx * 16u + c;
            if (idx >= app->buf_size) break;

            float cx = hex_x + (float)c * col_step + (c >= 8 ? 10.0f : 0.0f);
            SDL_FRect hr = { cx - 3.0f, ry + 1.0f, cw * 2.0f + 6.0f, row_h - 2.0f };
            SDL_FRect ar = { ascii_x + (float)c * (cw + 1.0f) - 1.0f, ry + 1.0f, cw + 2.0f, row_h - 2.0f };

            bool is_sel = (idx == app->selected);
            bool hover_h = ui_point_in_rect(mx, my, hr);
            bool hover_a = ui_point_in_rect(mx, my, ar);

            if (mouse_clicked && hover_h) { app->selected = idx; app->hex_edit_ascii = false; app_clear_edit(app); }
            else if (mouse_clicked && hover_a) { app->selected = idx; app->hex_edit_ascii = true; app_clear_edit(app); }

            if (is_sel || hover_h || app->modified[idx] || app->mismatch[idx]) {
                SDL_Color bg = is_sel ? (app->hex_edit_ascii ? COL_CELL_HOVER : COL_CELL_SEL)
                             : (app->mismatch[idx] ? COL_CELL_ERR
                             : (app->modified[idx] ? COL_CELL_MOD : COL_CELL_HOVER));
                ui_fill_rect(ui, hr, bg);
                if (is_sel && !app->hex_edit_ascii) ui_stroke_rect(ui, hr, COL_ACCENT);
            }

            char htxt[16];
            if (is_sel && !app->hex_edit_ascii && app->edit_len > 0) {
                snprintf(htxt, sizeof(htxt), "%s_", app->edit_buf);
            } else {
                snprintf(htxt, sizeof(htxt), "%02X", app->buf[idx]);
            }
            ui_mono_text(ui, cx, ry + 4.0f, htxt, byte_text_color(app, idx, is_sel), false);

            if (is_sel || hover_a || app->mismatch[idx]) {
                SDL_Color abg = is_sel ? (app->hex_edit_ascii ? COL_CELL_SEL : COL_CELL_HOVER)
                              : (app->mismatch[idx] ? COL_CELL_ERR : COL_CELL_HOVER);
                ui_fill_rect(ui, ar, abg);
                if (is_sel && app->hex_edit_ascii) ui_stroke_rect(ui, ar, COL_ACCENT);
            }
            uint8_t v = app->buf[idx];
            char ac[2] = { (v >= 0x20 && v <= 0x7E) ? (char)v : '.', '\0' };
            SDL_Color ac_col = is_sel ? COL_TEXT : ((v >= 0x20 && v <= 0x7E) ? COL_GREEN : COL_TEXT_MUTED);
            ui_mono_text(ui, ar.x + 1.0f, ry + 4.0f, ac, ac_col, false);
        }
    }

    SDL_SetRenderClipRect(app->ren, NULL);
}

static void render_view_text(AppState *app, SDL_FRect area, float mx, float my,
                             bool mouse_down, bool mouse_clicked) {
    UiCtx *ui = app->ui;
    uint32_t bpr = view_bytes_per_row(app);
    uint32_t total_rows = (app->buf_size + bpr - 1u) / bpr;

    SDL_FRect hdr = { area.x, area.y, area.w - 14.0f, 28.0f };
    ui_fill_rect(ui, hdr, COL_HEADER);
    ui_hline(ui, area.x, area.x + area.w, area.y + 28.0f, COL_BORDER);

    const char *mode_desc =
        (app->decode_mode == DECODE_ASCII) ? "Modo Texto [ASCII] — clique e digite para gravar texto direto no buffer" :
        (app->decode_mode == DECODE_HEX)   ? "Modo Texto [HEX] — fluxo continuo hexadecimal (clique e digite 0-9/A-F)" :
        (app->decode_mode == DECODE_BIN)   ? "Modo Texto [BINARIO] — fluxo 8-bit por byte (clique e digite 0/1)" :
                                             "Modo Texto [DECIMAL] — fluxo decimal 0..255 (clique e digite 0-9)";
    ui_label(ui, area.x + 12.0f, area.y + 6.0f, mode_desc, COL_TEXT_DIM, 0);

    float cw = ui_mono_char_w(ui, false);
    float lh = ui_mono_line_h(ui, false);
    float row_h = lh + 8.0f;

    SDL_FRect body = { area.x, area.y + 29.0f, area.w - 14.0f, area.h - 29.0f };
    float visible_rows = body.h / row_h;
    SDL_FRect sb = { area.x + area.w - 14.0f, body.y, 14.0f, body.h };
    draw_scrollbar(app, sb, (float)total_rows, visible_rows, mx, my, mouse_down, mouse_clicked);

    uint32_t first_row = (uint32_t)app->scroll_row;
    uint32_t max_vis = (uint32_t)ceilf(visible_rows) + 1u;

    SDL_Rect clip = { (int)body.x, (int)body.y, (int)body.w, (int)body.h };
    SDL_SetRenderClipRect(app->ren, &clip);

    float gutter_w = cw * 9.5f;
    float data_x = body.x + gutter_w + 10.0f;
    float token_w = cw * 1.15f;
    if (app->decode_mode == DECODE_HEX) token_w = cw * 3.0f;
    else if (app->decode_mode == DECODE_DEC) token_w = cw * 4.0f;
    else if (app->decode_mode == DECODE_BIN) token_w = cw * 9.3f;

    for (uint32_t r = 0; r < max_vis; r++) {
        uint32_t row_idx = first_row + r;
        if (row_idx >= total_rows) break;
        float ry = body.y + (float)r * row_h;

        ui_fill_rect(ui, (SDL_FRect){ body.x, ry, gutter_w, row_h }, COL_HEADER);
        ui_vline(ui, body.x + gutter_w, ry, ry + row_h, COL_BORDER);

        char lno[16];
        snprintf(lno, sizeof(lno), "%06X", row_idx * bpr);
        ui_mono_text(ui, body.x + 8.0f, ry + 4.0f, lno, COL_TEXT_MUTED, false);

        for (uint32_t c = 0; c < bpr; c++) {
            uint32_t idx = row_idx * bpr + c;
            if (idx >= app->buf_size) break;

            float tx = data_x + (float)c * token_w;
            SDL_FRect tr = { tx - 2.0f, ry + 1.0f, token_w, row_h - 2.0f };
            bool is_sel = (idx == app->selected);
            bool hover = ui_point_in_rect(mx, my, tr);

            if (mouse_clicked && hover) { app->selected = idx; app_clear_edit(app); }
            if (is_sel || hover || app->modified[idx] || app->mismatch[idx]) {
                SDL_Color bg = is_sel ? COL_CELL_SEL
                             : (app->mismatch[idx] ? COL_CELL_ERR
                             : (app->modified[idx] ? COL_CELL_MOD : COL_CELL_HOVER));
                ui_fill_rect(ui, tr, bg);
                if (is_sel) ui_stroke_rect(ui, tr, COL_ACCENT);
            }

            char tok[16];
            if (is_sel && app->edit_len > 0 && app->decode_mode != DECODE_ASCII) {
                snprintf(tok, sizeof(tok), "%s_", app->edit_buf);
            } else if (app->decode_mode == DECODE_ASCII) {
                uint8_t v = app->buf[idx];
                tok[0] = (v >= 0x20 && v <= 0x7E) ? (char)v : '.';
                tok[1] = '\0';
            } else {
                format_byte(app->buf[idx], app->decode_mode, tok, sizeof(tok));
            }
            ui_mono_text(ui, tx, ry + 4.0f, tok, byte_text_color(app, idx, is_sel), false);
        }
    }

    SDL_SetRenderClipRect(app->ren, NULL);
}

static void render_view_csv(AppState *app, SDL_FRect area, float mx, float my,
                            bool mouse_down, bool mouse_clicked) {
    UiCtx *ui = app->ui;
    uint32_t bpr = app->csv_detailed ? 1u : 16u;
    uint32_t total_rows = (app->buf_size + bpr - 1u) / bpr;

    float cw = ui_mono_char_w(ui, false);
    float lh = ui_mono_line_h(ui, false);
    float row_h = lh + 7.0f;

    SDL_FRect hdr = { area.x, area.y, area.w - 14.0f, 28.0f };
    ui_fill_rect(ui, hdr, COL_HEADER);
    ui_hline(ui, area.x, area.x + area.w, area.y + 28.0f, COL_BORDER);

    if (app->csv_detailed) {
        ui_mono_text(ui, area.x + 14.0f, area.y + 6.0f,
                     "Offset     , Hex    , Dec   , Bin        , ASCII   |  CSV Linha Completa",
                     COL_ACCENT, false);
    } else {
        char head[128];
        const char *dn = (app->decode_mode == DECODE_ASCII) ? "ASCII" :
                         (app->decode_mode == DECODE_HEX)   ? "HEX" :
                         (app->decode_mode == DECODE_BIN)   ? "BIN" : "DEC";
        snprintf(head, sizeof(head), "CSV Matriz 16 colunas [%s]: Offset,+0,+1,+2,...,+F", dn);
        ui_mono_text(ui, area.x + 14.0f, area.y + 6.0f, head, COL_ACCENT, false);
    }

    SDL_FRect body = { area.x, area.y + 29.0f, area.w - 14.0f, area.h - 29.0f };
    float visible_rows = body.h / row_h;
    SDL_FRect sb = { area.x + area.w - 14.0f, body.y, 14.0f, body.h };
    draw_scrollbar(app, sb, (float)total_rows, visible_rows, mx, my, mouse_down, mouse_clicked);

    uint32_t first_row = (uint32_t)app->scroll_row;
    uint32_t max_vis = (uint32_t)ceilf(visible_rows) + 1u;

    SDL_Rect clip = { (int)body.x, (int)body.y, (int)body.w, (int)body.h };
    SDL_SetRenderClipRect(app->ren, &clip);

    for (uint32_t r = 0; r < max_vis; r++) {
        uint32_t row_idx = first_row + r;
        if (row_idx >= total_rows) break;
        float ry = body.y + (float)r * row_h;

        if (app->csv_detailed) {
            uint32_t idx = row_idx;
            uint8_t v = app->buf[idx];
            SDL_FRect rr = { body.x, ry, body.w, row_h };
            bool is_sel = (idx == app->selected);
            bool hover = ui_point_in_rect(mx, my, rr);

            if (mouse_clicked && hover) { app->selected = idx; app_clear_edit(app); }

            SDL_Color bg = is_sel ? COL_CELL_SEL
                         : (app->mismatch[idx] ? COL_CELL_ERR
                         : (app->modified[idx] ? COL_CELL_MOD
                         : (hover ? COL_CELL_HOVER : ((idx % 2 == 0) ? COL_BG : COL_SURFACE))));
            ui_fill_rect(ui, rr, bg);
            if (is_sel) ui_stroke_rect(ui, rr, COL_ACCENT);

            char bin[12], asc[8];
            format_byte_bin(v, bin, sizeof(bin));
            format_byte_ascii_label(v, asc, sizeof(asc));

            char col_off[16], col_hex[16], col_dec[16], col_bin[16], col_asc[16], raw_csv[72];
            snprintf(col_off, sizeof(col_off), "0x%06X", idx);
            snprintf(col_hex, sizeof(col_hex), "0x%02X", v);
            snprintf(col_dec, sizeof(col_dec), "%3u", (unsigned)v);
            snprintf(col_bin, sizeof(col_bin), "%s", bin);
            snprintf(col_asc, sizeof(col_asc), "\"%s\"", asc);
            snprintf(raw_csv, sizeof(raw_csv), "0x%06X,0x%02X,%u,%s,\"%s\"", idx, v, (unsigned)v, bin, asc);

            float x = body.x + 14.0f;
            ui_mono_text(ui, x, ry + 3.0f, col_off, COL_TEXT_DIM, false); x += cw * 12.0f;
            ui_mono_text(ui, x, ry + 3.0f, col_hex,
                         app->decode_mode == DECODE_HEX ? COL_ACCENT : COL_TEXT, false); x += cw * 9.0f;
            ui_mono_text(ui, x, ry + 3.0f, col_dec,
                         app->decode_mode == DECODE_DEC ? COL_ACCENT : COL_TEXT, false); x += cw * 8.0f;
            ui_mono_text(ui, x, ry + 3.0f, col_bin,
                         app->decode_mode == DECODE_BIN ? COL_ACCENT : COL_PURPLE, false); x += cw * 13.0f;
            ui_mono_text(ui, x, ry + 3.0f, col_asc,
                         app->decode_mode == DECODE_ASCII ? COL_GREEN : COL_TEXT_DIM, false); x += cw * 9.5f;
            ui_mono_text(ui, x, ry + 3.0f, raw_csv, COL_TEXT_MUTED, false);
        } else {
            uint32_t base = row_idx * 16u;
            if (row_idx % 2 == 1) {
                ui_fill_rect(ui, (SDL_FRect){ body.x, ry, body.w, row_h }, COL_SURFACE);
            }

            char off[14];
            snprintf(off, sizeof(off), "0x%06X", base);
            float x = body.x + 8.0f;
            ui_mono_text(ui, x, ry + 3.0f, off, COL_TEXT_DIM, true);
            x += ui_mono_char_w(ui, true) * 9.2f;

            bool use_small = (app->decode_mode == DECODE_BIN);
            float scw = ui_mono_char_w(ui, use_small);
            float step = (app->decode_mode == DECODE_BIN) ? (scw * 9.4f)
                       : (app->decode_mode == DECODE_DEC) ? (scw * 4.8f)
                       : (scw * 4.5f);

            for (uint32_t c = 0; c < 16; c++) {
                uint32_t idx = base + c;
                if (idx >= app->buf_size) break;
                float cx = x + (float)c * step;
                SDL_FRect cr = { cx - 2.0f, ry + 1.0f, step - 2.0f, row_h - 2.0f };
                bool is_sel = (idx == app->selected);
                bool hover = ui_point_in_rect(mx, my, cr);
                if (mouse_clicked && hover) { app->selected = idx; app_clear_edit(app); }
                if (is_sel || hover || app->modified[idx] || app->mismatch[idx]) {
                    ui_fill_rect(ui, cr, byte_cell_bg(app, idx, is_sel, hover));
                    if (is_sel) ui_stroke_rect(ui, cr, COL_ACCENT);
                }
                char tok[16], out[20];
                format_byte(app->buf[idx], app->decode_mode, tok, sizeof(tok));
                snprintf(out, sizeof(out), ",%s", tok);
                ui_mono_text(ui, cx, ry + 3.0f, out, byte_text_color(app, idx, is_sel), use_small);
            }
        }
    }

    SDL_SetRenderClipRect(app->ren, NULL);
}

static void render_view_cells(AppState *app, SDL_FRect area, float mx, float my,
                              bool mouse_down, bool mouse_clicked) {
    UiCtx *ui = app->ui;
    uint32_t cols = (app->decode_mode == DECODE_BIN) ? 8u : 16u;
    uint32_t total_rows = (app->buf_size + cols - 1u) / cols;

    float gutter_w = 72.0f;
    float grid_w = area.w - 14.0f - gutter_w - 12.0f;
    float cell_w = floorf(grid_w / (float)cols);
    if (cell_w < 38.0f) cell_w = 38.0f;
    float cell_h = 44.0f;

    SDL_FRect hdr = { area.x, area.y, area.w - 14.0f, 28.0f };
    ui_fill_rect(ui, hdr, COL_HEADER);
    ui_hline(ui, area.x, area.x + area.w, area.y + 28.0f, COL_BORDER);
    ui_mono_text(ui, area.x + 8.0f, area.y + 7.0f, "ARRAY", COL_TEXT_DIM, true);

    for (uint32_t c = 0; c < cols; c++) {
        SDL_FRect ch = { area.x + gutter_w + (float)c * cell_w, area.y, cell_w, 28.0f };
        char lbl[8];
        snprintf(lbl, sizeof(lbl), "[+%X]", c);
        ui_mono_text_centered(ui, ch, lbl, COL_ACCENT, true);
    }

    SDL_FRect body = { area.x, area.y + 29.0f, area.w - 14.0f, area.h - 29.0f };
    float visible_rows = body.h / cell_h;
    SDL_FRect sb = { area.x + area.w - 14.0f, body.y, 14.0f, body.h };
    draw_scrollbar(app, sb, (float)total_rows, visible_rows, mx, my, mouse_down, mouse_clicked);

    uint32_t first_row = (uint32_t)app->scroll_row;
    uint32_t max_vis = (uint32_t)ceilf(visible_rows) + 1u;

    SDL_Rect clip = { (int)body.x, (int)body.y, (int)body.w, (int)body.h };
    SDL_SetRenderClipRect(app->ren, &clip);

    for (uint32_t r = 0; r < max_vis; r++) {
        uint32_t row_idx = first_row + r;
        if (row_idx >= total_rows) break;
        float ry = body.y + (float)r * cell_h;

        SDL_FRect rh = { body.x + 2.0f, ry + 2.0f, gutter_w - 6.0f, cell_h - 4.0f };
        ui_fill_rect(ui, rh, COL_HEADER);
        ui_stroke_rect(ui, rh, COL_BORDER);
        char rlbl[12];
        snprintf(rlbl, sizeof(rlbl), "%06X", row_idx * cols);
        ui_mono_text_centered(ui, rh, rlbl, COL_TEXT_DIM, true);

        for (uint32_t c = 0; c < cols; c++) {
            uint32_t idx = row_idx * cols + c;
            if (idx >= app->buf_size) break;

            SDL_FRect cell = {
                body.x + gutter_w + (float)c * cell_w + 2.0f,
                ry + 2.0f, cell_w - 4.0f, cell_h - 4.0f
            };
            bool is_sel = (idx == app->selected);
            bool hover = ui_point_in_rect(mx, my, cell);

            if (mouse_clicked && hover) { app->selected = idx; app_clear_edit(app); }

            ui_fill_rect(ui, cell, byte_cell_bg(app, idx, is_sel, hover));
            ui_stroke_rect(ui, cell, is_sel ? COL_ACCENT : (hover ? COL_BORDER_HI : COL_BORDER));

            char idxs[10];
            snprintf(idxs, sizeof(idxs), "%X", idx & 0xFFFFu);
            ui_mono_text(ui, cell.x + 4.0f, cell.y + 2.0f, idxs, COL_TEXT_MUTED, true);

            if (app->modified[idx]) {
                ui_fill_rect(ui, (SDL_FRect){ cell.x + cell.w - 7.0f, cell.y + 4.0f, 4.0f, 4.0f }, COL_AMBER);
            }

            char val_str[16];
            if (is_sel && app->edit_len > 0) {
                snprintf(val_str, sizeof(val_str), "%s_", app->edit_buf);
            } else {
                format_byte(app->buf[idx], app->decode_mode, val_str, sizeof(val_str));
            }
            SDL_FRect val_r = { cell.x, cell.y + 13.0f, cell.w, cell.h - 14.0f };
            bool use_small = (app->decode_mode == DECODE_BIN && cell_w < 84.0f);
            ui_mono_text_centered(ui, val_r, val_str, byte_text_color(app, idx, is_sel), use_small);
        }
    }

    SDL_SetRenderClipRect(app->ren, NULL);
}

/* ==================== Right Sidebar ==================== */

static void render_sidebar(AppState *app, SDL_FRect side, float mx, float my, bool mouse_clicked) {
    UiCtx *ui = app->ui;
    const EepromChip *chip = chip_get(app->chip_idx);
    uint32_t sel = app->selected;
    if (sel >= app->buf_size) sel = 0;
    uint8_t v = app->buf[sel];

    float y = side.y;
    float w = side.w;

    /* Card 1: Byte Inspector + Clickable 8-bit toggles */
    float c1_h = 226.0f;
    SDL_FRect c1 = { side.x, y, w, c1_h };
    ui_card_begin(ui, c1, "Inspetor de Byte (Multi-Decode)");

    char line[80];
    float cy = c1.y + 34.0f;
    snprintf(line, sizeof(line), "Offset: 0x%06X (%u)", sel, sel);
    ui_mono_text(ui, c1.x + 10.0f, cy, line, COL_ACCENT, false);
    cy += 22.0f;

    char asc[10], bin[12];
    format_byte_ascii_label(v, asc, sizeof(asc));
    format_byte_bin(v, bin, sizeof(bin));

    snprintf(line, sizeof(line), "HEX:   0x%02X    ASCII: '%s'", v, asc);
    ui_mono_text(ui, c1.x + 10.0f, cy, line, COL_TEXT, false);
    cy += 20.0f;

    snprintf(line, sizeof(line), "DEC:   %3u (i8: %+d)", (unsigned)v, (int)(int8_t)v);
    ui_mono_text(ui, c1.x + 10.0f, cy, line, COL_TEXT, false);
    cy += 20.0f;

    snprintf(line, sizeof(line), "BIN:   %.4s %.4s", bin, bin + 4);
    ui_mono_text(ui, c1.x + 10.0f, cy, line, COL_PURPLE, false);
    cy += 22.0f;

    ui_label(ui, c1.x + 10.0f, cy, "Bits (clique para alternar b7..b0):", COL_TEXT_DIM, 0);
    cy += 18.0f;
    float bw = (w - 20.0f - 7.0f * 4.0f) / 8.0f;
    for (int b = 7; b >= 0; b--) {
        int col_i = 7 - b;
        SDL_FRect br = { c1.x + 10.0f + (float)col_i * (bw + 4.0f), cy, bw, 32.0f };
        bool bit_on = ((v >> b) & 1u) != 0;
        bool hover = ui_point_in_rect(mx, my, br);
        if (mouse_clicked && hover && !app->job_running) {
            app_set_byte(app, sel, (uint8_t)(v ^ (1u << b)));
            v = app->buf[sel];
            bit_on = !bit_on;
        }
        ui_fill_rect(ui, br, bit_on ? COL_BTN_ACTIVE : COL_BG);
        ui_stroke_rect(ui, br, hover ? COL_ACCENT : COL_BORDER);
        char bnum[4], bval[4];
        snprintf(bnum, sizeof(bnum), "b%d", b);
        snprintf(bval, sizeof(bval), "%d", bit_on ? 1 : 0);
        ui_mono_text_centered(ui, (SDL_FRect){ br.x, br.y + 1.0f, br.w, 13.0f }, bnum, COL_TEXT_MUTED, true);
        ui_mono_text_centered(ui, (SDL_FRect){ br.x, br.y + 13.0f, br.w, 18.0f }, bval,
                              bit_on ? COL_TEXT : COL_TEXT_DIM, false);
    }
    cy += 38.0f;

    uint16_t u16 = (sel + 1 < app->buf_size)
        ? (uint16_t)(app->buf[sel] | ((uint16_t)app->buf[sel + 1] << 8))
        : (uint16_t)app->buf[sel];
    uint32_t u32 = 0;
    for (uint32_t k = 0; k < 4 && sel + k < app->buf_size; k++) {
        u32 |= ((uint32_t)app->buf[sel + k] << (8u * k));
    }
    snprintf(line, sizeof(line), "u16LE: %5u | u32LE: 0x%08X", u16, u32);
    ui_mono_text(ui, c1.x + 10.0f, cy, line, COL_TEXT_DIM, true);

    y += c1_h + 8.0f;

    /* Card 2: Chip & Checksum Info */
    float c2_h = 136.0f;
    SDL_FRect c2 = { side.x, y, w, c2_h };
    ui_card_begin(ui, c2, "Chip & Integridade");
    cy = c2.y + 34.0f;

    char sz_str[20];
    format_size_human(chip->size_bytes, sz_str, sizeof(sz_str));
    snprintf(line, sizeof(line), "Chip: %s (%s / Pag %uB)", chip->name, sz_str, chip->page_size);
    ui_mono_text(ui, c2.x + 10.0f, cy, line, COL_TEXT, true); cy += 18.0f;

    if (app->bus_mode == BUS_SPI) {
        snprintf(line, sizeof(line), "Modo: SPI 3-Fios (%uB addr, %s)",
                 chip->addr_bytes, chip->voltage_3v3 ? "3.3V!" : "5V/3.3V");
        ui_mono_text(ui, c2.x + 10.0f, cy, line, chip->voltage_3v3 ? COL_AMBER : COL_TEXT_DIM, true);
    } else {
        snprintf(line, sizeof(line), "I2C:  0x%02X (%u byte%s addr)",
                 app->i2c_addr, chip->addr_bytes, chip->addr_bytes > 1 ? "s" : "");
        ui_mono_text(ui, c2.x + 10.0f, cy, line, COL_TEXT_DIM, true);
    }
    cy += 18.0f;

    snprintf(line, sizeof(line), "CRC32: 0x%08X   SUM16: 0x%04X", app->crc32, app->sum16);
    ui_mono_text(ui, c2.x + 10.0f, cy, line, COL_GREEN, true); cy += 18.0f;

    snprintf(line, sizeof(line), "Modificados: %u   Erros Verify: %u",
             app->modified_count, app->mismatch_count);
    ui_mono_text(ui, c2.x + 10.0f, cy, line,
                 app->mismatch_count > 0 ? COL_RED : (app->modified_count > 0 ? COL_AMBER : COL_TEXT_DIM), true);
    cy += 18.0f;

    if (app->bus_mode == BUS_SPI) {
        if (app->has_jedec) {
            snprintf(line, sizeof(line), "JEDEC: %02X %02X %02X (%s) SR:%02X",
                     app->last_jedec.mfr, app->last_jedec.type, app->last_jedec.cap,
                     chip_jedec_vendor_name(app->last_jedec.mfr), app->last_jedec.status_reg);
            ui_mono_text(ui, c2.x + 10.0f, cy, line, COL_ACCENT, true);
        } else {
            ui_mono_text(ui, c2.x + 10.0f, cy, "SPI: clique em 'Detectar ID'", COL_TEXT_MUTED, true);
        }
    } else if (app->scanned_count > 0) {
        char scan_txt[64] = "Bus: ";
        for (int i = 0; i < app->scanned_count && i < 6; i++) {
            char a[8];
            snprintf(a, sizeof(a), "%s0x%02X", i ? " " : "", app->scanned_addrs[i]);
            strncat(scan_txt, a, sizeof(scan_txt) - strlen(scan_txt) - 1);
        }
        ui_mono_text(ui, c2.x + 10.0f, cy, scan_txt, COL_ACCENT, true);
    } else {
        ui_mono_text(ui, c2.x + 10.0f, cy, "Bus: clique em 'Scan I2C'", COL_TEXT_MUTED, true);
    }

    y += c2_h + 8.0f;

    /* Card 3: Context-Aware Pinout Reference (I2C vs SPI 3.3V!) */
    float c3_h = 128.0f;
    SDL_FRect c3 = { side.x, y, w, c3_h };
    if (app->bus_mode == BUS_SPI) {
        ui_card_begin(ui, c3, "Pinagem SPI 3-Fios (MX25L4005 3.3V!)");
        cy = c3.y + 33.0f;
        ui_mono_text(ui, c3.x + 10.0f, cy, "P0 -> SI(5), [1k]->SO(2) +4.7k->3.3V", COL_GREEN, true); cy += 17.0f;
        ui_mono_text(ui, c3.x + 10.0f, cy, "P2 -> CLK(6)             +4.7k->3.3V", COL_ACCENT, true); cy += 17.0f;
        ui_mono_text(ui, c3.x + 10.0f, cy, "P1 -> [1k/2k div] -> /CS(1) (3.3V)", COL_PURPLE, true); cy += 17.0f;
        ui_mono_text(ui, c3.x + 10.0f, cy, "VCC(8),/WP(3),/HOLD(7) -> 3.3V ONLY!", COL_RED, true); cy += 17.0f;
        ui_mono_text(ui, c3.x + 10.0f, cy, "GND(4) -> GND comum (Digispark+3.3V)", COL_TEXT_DIM, true);
    } else {
        ui_card_begin(ui, c3, "Pinagem I2C (Digispark <-> 24Cxx)");
        cy = c3.y + 34.0f;
        ui_mono_text(ui, c3.x + 10.0f, cy, "P0 (PB0) -> Pino 5 SDA (+4.7k 5V)", COL_GREEN, true); cy += 18.0f;
        ui_mono_text(ui, c3.x + 10.0f, cy, "P2 (PB2) -> Pino 6 SCL (+4.7k 5V)", COL_ACCENT, true); cy += 18.0f;
        ui_mono_text(ui, c3.x + 10.0f, cy, "5V / GND -> Pino 8 VCC / Pino 4 GND", COL_TEXT_DIM, true); cy += 18.0f;
        ui_mono_text(ui, c3.x + 10.0f, cy, "A0,A1,A2,WP (1,2,3,7) -> GND (0x50)", COL_AMBER, true);
    }

    y += c3_h + 8.0f;

    /* Card 4: Activity Log */
    float rem_h = (side.y + side.h) - y;
    if (rem_h >= 72.0f) {
        SDL_FRect c4 = { side.x, y, w, rem_h };
        ui_card_begin(ui, c4, "Log de Atividade");

        SDL_Rect clip = { (int)(c4.x + 6), (int)(c4.y + 30), (int)(c4.w - 12), (int)(c4.h - 34) };
        SDL_SetRenderClipRect(app->ren, &clip);

        int max_lines = (int)((c4.h - 36.0f) / 16.0f);
        int start = app->log_count - max_lines;
        if (start < 0) start = 0;

        float ly = c4.y + 32.0f;
        for (int i = start; i < app->log_count; i++) {
            ui_mono_text(ui, c4.x + 8.0f, ly, app->logs[i].text, app->logs[i].color, true);
            ly += 16.0f;
        }
        SDL_SetRenderClipRect(app->ren, NULL);
    }
}

/* ==================== Main Application Loop ==================== */

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    if (!TTF_Init()) {
        fprintf(stderr, "TTF_Init failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    AppState *app = (AppState *)calloc(1, sizeof(AppState));
    if (!app) return 1;

    app->window = SDL_CreateWindow(
        "ATtiny85 EEPROM & SPI Flash Programmer — CH341-Style (SDL3 / C)",
        1380, 860,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY
    );
    if (!app->window) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetWindowMinimumSize(app->window, 1120, 700);

    app->ren = SDL_CreateRenderer(app->window, NULL);
    if (!app->ren) {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetRenderVSync(app->ren, 1);

    app->ui = ui_create(app->ren);
    app->usb = usb_dev_create();
    app->job_mutex = SDL_CreateMutex();
    app->dlg_mutex = SDL_CreateMutex();

    app->i2c_addr = 0x50;
    app->view_mode = VIEW_HEX;
    app->decode_mode = DECODE_HEX;
    app->csv_detailed = true;

    /* Start on I2C 24C02 (user can toggle to SPI MX25L4005 in 1 click!) */
    app_select_chip(app, 1, false);
    fill_demo_buffer(app->buf, app->buf_size, chip_get(app->chip_idx));
    app->stats_dirty = true;

    app_log(app, COL_ACCENT, "ATtiny85 Programmer Dual I2C+SPI pronto (F1-F4 Views, F5-F8 Decode)");
    app_try_connect(app, true);

    SDL_StartTextInput(app->window);

    bool running = true;
    while (running) {
        bool mouse_clicked = false;
        float mx = 0.0f, my = 0.0f;
        SDL_MouseButtonFlags mb = SDL_GetMouseState(&mx, &my);
        bool mouse_down = (mb & SDL_BUTTON_LMASK) != 0;

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                mouse_clicked = true;
                mx = ev.button.x;
                my = ev.button.y;
            } else if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
                app->scroll_row -= ev.wheel.y * 3.0f;
                if (app->scroll_row < 0.0f) app->scroll_row = 0.0f;
                if (app->scroll_row > app->max_scroll_row) app->scroll_row = app->max_scroll_row;
            } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                handle_keydown(app, ev.key.key);
            } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
                handle_text_input(app, ev.text.text);
            }
        }

        app_poll_job(app);
        app_poll_dialog(app);
        if (app->stats_dirty) app_recalc_stats(app);

        int win_w = 1380, win_h = 860;
        SDL_GetWindowSize(app->window, &win_w, &win_h);
        float W = (float)win_w;
        float H = (float)win_h;

        ui_begin_frame(app->ui, mx, my, mouse_down, mouse_clicked);

        SDL_SetRenderDrawColor(app->ren, COL_BG.r, COL_BG.g, COL_BG.b, 255);
        SDL_RenderClear(app->ren);

        /* ================= ROW 1: Top Header Bar (52px) ================= */
        ui_fill_rect(app->ui, (SDL_FRect){ 0, 0, W, 52.0f }, COL_HEADER);
        ui_hline(app->ui, 0, W, 52.0f, COL_BORDER);

        ui_label(app->ui, 14.0f, 14.0f, "ATtiny85 EEPROM", COL_ACCENT, 2);

        /* Connection Badge */
        if (app->connected) {
            char conn_lbl[40];
            snprintf(conn_lbl, sizeof(conn_lbl), "USB v%u.%u", app->dev_info.ver_major, app->dev_info.ver_minor);
            ui_badge(app->ui, (SDL_FRect){ 194.0f, 13.0f, 88.0f, 26.0f }, conn_lbl, (SDL_Color){16, 60, 44, 255}, COL_GREEN);
        } else {
            ui_badge(app->ui, (SDL_FRect){ 194.0f, 13.0f, 102.0f, 26.0f }, "Desconectado", (SDL_Color){68, 28, 30, 255}, COL_RED);
        }

        if (ui_button(app->ui, (SDL_FRect){ 304.0f, 11.0f, 92.0f, 30.0f }, "Reconectar", BTN_NORMAL, app->job_running)) {
            app_try_connect(app, false);
        }
        if (ui_button(app->ui, (SDL_FRect){ 402.0f, 11.0f, 60.0f, 30.0f }, app->led_state ? "LED:ON" : "LED",
                      app->led_state ? BTN_ACTIVE : BTN_NORMAL,
                      !app->connected || app->job_running || app->bus_mode == BUS_SPI)) {
            uint8_t next_mode = app->led_state ? 2 : 1;
            if (usb_dev_set_led(app->usb, next_mode, &app->led_state)) {
                app_log(app, COL_ACCENT, "LED Digispark: %s", app->led_state ? "LIGADO" : "AUTO/OFF");
            } else {
                app->connected = false;
                app_log(app, COL_RED, "Perda de conexao ao alternar LED");
            }
        }

        /* Bus Mode Switcher: [ I2C 24Cxx ] [ SPI 25xxx ] */
        float bx_bus = 478.0f;
        if (ui_button(app->ui, (SDL_FRect){ bx_bus, 11.0f, 88.0f, 30.0f }, "I2C 24Cxx",
                      app->bus_mode == BUS_I2C ? BTN_ACTIVE : BTN_NORMAL, app->job_running)) {
            if (app->bus_mode != BUS_I2C) {
                app_select_chip(app, 1, true); /* 24C02 */
            }
        }
        if (ui_button(app->ui, (SDL_FRect){ bx_bus + 92.0f, 11.0f, 92.0f, 30.0f }, "SPI 25xxx",
                      app->bus_mode == BUS_SPI ? BTN_ACTIVE : BTN_NORMAL, app->job_running)) {
            if (app->bus_mode != BUS_SPI) {
                app_select_chip(app, chip_first_for_bus(BUS_SPI), true); /* MX25L4005 */
            }
        }

        /* Chip Selector (< MX25L4005 (512 KB) >) */
        const EepromChip *chip = chip_get(app->chip_idx);
        float cx = W - 472.0f;
        if (cx < 674.0f) cx = 674.0f;
        ui_label(app->ui, cx, 17.0f, "Chip:", COL_TEXT_DIM, 1);
        if (ui_button(app->ui, (SDL_FRect){ cx + 44.0f, 11.0f, 28.0f, 30.0f }, "<", BTN_NORMAL, app->job_running)) {
            app_select_chip(app, chip_next_for_bus(app->chip_idx, app->bus_mode, -1), true);
            chip = chip_get(app->chip_idx);
        }
        char sz_lbl[16], chip_lbl[44];
        format_size_human(chip->size_bytes, sz_lbl, sizeof(sz_lbl));
        snprintf(chip_lbl, sizeof(chip_lbl), "%s (%s)", chip->name, sz_lbl);
        ui_badge(app->ui, (SDL_FRect){ cx + 76.0f, 11.0f, 162.0f, 30.0f }, chip_lbl, COL_CARD, COL_TEXT);
        if (ui_button(app->ui, (SDL_FRect){ cx + 242.0f, 11.0f, 28.0f, 30.0f }, ">", BTN_NORMAL, app->job_running)) {
            app_select_chip(app, chip_next_for_bus(app->chip_idx, app->bus_mode, +1), true);
            chip = chip_get(app->chip_idx);
        }

        /* Right of Chip Selector: I2C Addr (< 0x50 >) OR SPI Voltage Safety Badge */
        float ix = cx + 280.0f;
        if (app->bus_mode == BUS_I2C) {
            ui_label(app->ui, ix, 17.0f, "I2C:", COL_TEXT_DIM, 1);
            if (ui_button(app->ui, (SDL_FRect){ ix + 34.0f, 11.0f, 26.0f, 30.0f }, "<", BTN_NORMAL, app->job_running)) {
                app->i2c_addr = (app->i2c_addr <= 0x50) ? 0x57 : (uint8_t)(app->i2c_addr - 1);
            }
            char addr_lbl[12];
            snprintf(addr_lbl, sizeof(addr_lbl), "0x%02X", app->i2c_addr);
            ui_badge(app->ui, (SDL_FRect){ ix + 64.0f, 11.0f, 56.0f, 30.0f }, addr_lbl, COL_CARD, COL_ACCENT);
            if (ui_button(app->ui, (SDL_FRect){ ix + 124.0f, 11.0f, 26.0f, 30.0f }, ">", BTN_NORMAL, app->job_running)) {
                app->i2c_addr = (app->i2c_addr >= 0x57) ? 0x50 : (uint8_t)(app->i2c_addr + 1);
            }
        } else {
            if (chip->voltage_3v3) {
                ui_badge(app->ui, (SDL_FRect){ ix, 11.0f, 152.0f, 30.0f }, "ATENCAO: 3.3V ONLY!",
                         (SDL_Color){80, 26, 26, 255}, COL_AMBER);
            } else {
                ui_badge(app->ui, (SDL_FRect){ ix, 11.0f, 152.0f, 30.0f }, "SPI EEPROM (3.3/5V)",
                         COL_CARD, COL_GREEN);
            }
        }

        /* ================= ROW 2: Hardware & File Action Bar (46px) ================= */
        ui_fill_rect(app->ui, (SDL_FRect){ 0, 52.0f, W, 46.0f }, COL_TOOLBAR);
        ui_hline(app->ui, 0, W, 98.0f, COL_BORDER);

        float bx = 12.0f, by = 60.0f, bh = 30.0f;

        if (app->bus_mode == BUS_SPI) {
            if (ui_button(app->ui, (SDL_FRect){ bx, by, 96.0f, bh }, "Detectar ID", BTN_NORMAL, app->job_running)) {
                app_start_job(app, JOB_DETECT_SPI);
            }
            bx += 102.0f;
        } else {
            if (ui_button(app->ui, (SDL_FRect){ bx, by, 96.0f, bh }, "Scan I2C", BTN_NORMAL, app->job_running)) {
                app_start_job(app, JOB_SCAN_I2C);
            }
            bx += 102.0f;
        }

        if (ui_button(app->ui, (SDL_FRect){ bx, by, 82.0f, bh }, "Ler Chip", BTN_PRIMARY, app->job_running)) {
            app_start_job(app, JOB_READ);
        }
        bx += 88.0f;
        if (ui_button(app->ui, (SDL_FRect){ bx, by, 98.0f, bh }, "Gravar Chip", BTN_PRIMARY, app->job_running)) {
            app_start_job(app, JOB_WRITE);
        }
        bx += 104.0f;
        if (ui_button(app->ui, (SDL_FRect){ bx, by, 84.0f, bh }, "Verificar", BTN_NORMAL, app->job_running)) {
            app_start_job(app, JOB_VERIFY);
        }
        bx += 90.0f;
        if (ui_button(app->ui, (SDL_FRect){ bx, by, 72.0f, bh }, "Blank?", BTN_NORMAL, app->job_running)) {
            app_start_job(app, JOB_BLANK);
        }
        bx += 78.0f;
        if (ui_button(app->ui, (SDL_FRect){ bx, by, 102.0f, bh }, "Apagar Chip", BTN_DANGER, app->job_running)) {
            app_start_job(app, JOB_ERASE_CHIP);
        }
        bx += 114.0f;

        ui_vline(app->ui, bx - 6.0f, 58.0f, 92.0f, COL_BORDER);

        if (ui_button(app->ui, (SDL_FRect){ bx, by, 84.0f, bh }, "Abrir .bin", BTN_NORMAL, app->job_running)) {
            open_file_dialog(app, DIALOG_OPEN_BIN);
        }
        bx += 90.0f;
        if (ui_button(app->ui, (SDL_FRect){ bx, by, 88.0f, bh }, "Salvar .bin", BTN_NORMAL, app->job_running)) {
            open_file_dialog(app, DIALOG_SAVE_BIN);
        }
        bx += 94.0f;
        if (ui_button(app->ui, (SDL_FRect){ bx, by, 94.0f, bh }, "Import CSV", BTN_NORMAL, app->job_running)) {
            open_file_dialog(app, DIALOG_IMPORT_CSV);
        }
        bx += 100.0f;
        if (ui_button(app->ui, (SDL_FRect){ bx, by, 94.0f, bh }, "Export CSV", BTN_NORMAL, app->job_running)) {
            open_file_dialog(app, DIALOG_EXPORT_CSV);
        }
        bx += 100.0f;
        if (ui_button(app->ui, (SDL_FRect){ bx, by, 68.0f, bh }, "Fill FF", BTN_NORMAL, app->job_running)) {
            memset(app->buf, 0xFF, app->buf_size);
            memset(app->modified, 1, app->buf_size);
            memset(app->mismatch, 0, app->buf_size);
            app->stats_dirty = true;
            app_log(app, COL_AMBER, "Buffer preenchido com 0xFF");
        }
        bx += 74.0f;
        if (ui_button(app->ui, (SDL_FRect){ bx, by, 64.0f, bh }, "Demo", BTN_NORMAL, app->job_running)) {
            fill_demo_buffer(app->buf, app->buf_size, chip);
            memset(app->modified, 0, app->buf_size);
            memset(app->mismatch, 0, app->buf_size);
            app->stats_dirty = true;
            app_log(app, COL_ACCENT, "Dados de demonstracao carregados no buffer");
        }

        /* ================= ROW 3: View Tabs & Decode Switcher (42px) ================= */
        ui_fill_rect(app->ui, (SDL_FRect){ 0, 98.0f, W, 42.0f }, COL_SURFACE);
        ui_hline(app->ui, 0, W, 140.0f, COL_BORDER);

        float tx = 12.0f, ty = 104.0f, th = 31.0f;
        if (ui_tab(app->ui, (SDL_FRect){ tx, ty, 108.0f, th }, "Hex Editor", app->view_mode == VIEW_HEX)) {
            app->view_mode = VIEW_HEX; app_clear_edit(app);
        }
        tx += 112.0f;
        if (ui_tab(app->ui, (SDL_FRect){ tx, ty, 114.0f, th }, "Modo Texto", app->view_mode == VIEW_TEXT)) {
            app->view_mode = VIEW_TEXT; app_clear_edit(app);
        }
        tx += 118.0f;
        if (ui_tab(app->ui, (SDL_FRect){ tx, ty, 104.0f, th }, "Modo CSV", app->view_mode == VIEW_CSV)) {
            app->view_mode = VIEW_CSV; app_clear_edit(app);
        }
        tx += 108.0f;
        if (ui_tab(app->ui, (SDL_FRect){ tx, ty, 144.0f, th }, "Array em Células", app->view_mode == VIEW_CELLS)) {
            app->view_mode = VIEW_CELLS; app_clear_edit(app);
        }
        tx += 156.0f;

        if (app->view_mode == VIEW_CSV) {
            if (ui_button(app->ui, (SDL_FRect){ tx, ty + 1.0f, 134.0f, 28.0f },
                          app->csv_detailed ? "Layout: Detalhado" : "Layout: Matriz 16", BTN_NORMAL, false)) {
                app->csv_detailed = !app->csv_detailed;
                app->scroll_row = 0.0f;
            }
            tx += 140.0f;
        }
        if (app->view_mode == VIEW_TEXT || app->view_mode == VIEW_CSV) {
            if (ui_button(app->ui, (SDL_FRect){ tx, ty + 1.0f, 84.0f, 28.0f }, "Copiar", BTN_NORMAL, false)) {
                copy_active_view_to_clipboard(app);
            }
        }

        float dx = W - 368.0f;
        ui_label(app->ui, dx, 111.0f, "Decode:", COL_TEXT_DIM, 1);
        dx += 60.0f;
        const char *dec_names[4] = { "ASCII", "HEX", "BIN", "DEC" };
        for (int d = 0; d < 4; d++) {
            if (ui_button(app->ui, (SDL_FRect){ dx + (float)d * 74.0f, ty + 1.0f, 70.0f, 28.0f },
                          dec_names[d], (app->decode_mode == (DecodeMode)d) ? BTN_ACTIVE : BTN_NORMAL, false)) {
                app->decode_mode = (DecodeMode)d;
                app_clear_edit(app);
            }
        }

        /* ================= MAIN SPLIT AREA ================= */
        float status_h = 34.0f;
        float body_y = 148.0f;
        float body_h = H - body_y - status_h - 8.0f;
        float side_w = 336.0f;
        float main_w = W - side_w - 28.0f;

        SDL_FRect main_panel = { 10.0f, body_y, main_w, body_h };
        ui_fill_rect(app->ui, main_panel, COL_BG);
        ui_stroke_rect(app->ui, main_panel, COL_BORDER);

        if (app->view_mode == VIEW_HEX)        render_view_hex(app, main_panel, mx, my, mouse_down, mouse_clicked);
        else if (app->view_mode == VIEW_TEXT)  render_view_text(app, main_panel, mx, my, mouse_down, mouse_clicked);
        else if (app->view_mode == VIEW_CSV)   render_view_csv(app, main_panel, mx, my, mouse_down, mouse_clicked);
        else                                   render_view_cells(app, main_panel, mx, my, mouse_down, mouse_clicked);

        SDL_FRect side_panel = { main_panel.x + main_panel.w + 8.0f, body_y, side_w, body_h };
        render_sidebar(app, side_panel, mx, my, mouse_clicked);

        /* ================= BOTTOM STATUS BAR (34px) ================= */
        ui_fill_rect(app->ui, (SDL_FRect){ 0, H - status_h, W, status_h }, COL_HEADER);
        ui_hline(app->ui, 0, W, H - status_h, COL_BORDER);

        if (app->job_running) {
            SDL_LockMutex(app->job_mutex);
            uint32_t done = app->job_done;
            uint32_t total = app->job_total ? app->job_total : 1;
            SDL_UnlockMutex(app->job_mutex);

            float frac = (float)done / (float)total;
            char ptxt[64];
            snprintf(ptxt, sizeof(ptxt), "%u / %u (%.0f%%)", done, total, frac * 100.0f);
            ui_progress_bar(app->ui, (SDL_FRect){ 12.0f, H - 27.0f, 320.0f, 20.0f }, frac, ptxt);

            if (ui_button(app->ui, (SDL_FRect){ 340.0f, H - 29.0f, 84.0f, 24.0f }, "Cancelar", BTN_DANGER, false)) {
                SDL_LockMutex(app->job_mutex);
                app->job_cancel = true;
                SDL_UnlockMutex(app->job_mutex);
            }
            ui_label(app->ui, 438.0f, H - 25.0f, "Executando operacao USB no ATtiny85...", COL_ACCENT, 0);
        } else if (app->edit_len > 0) {
            char ed[96];
            snprintf(ed, sizeof(ed), "Editando [0x%06X]: '%s'  (Enter=confirmar, Esc=cancelar)",
                     app->selected, app->edit_buf);
            ui_label(app->ui, 14.0f, H - 24.0f, ed, COL_AMBER, 1);
        } else {
            ui_label(app->ui, 14.0f, H - 24.0f, app->status_line, COL_TEXT_DIM, 0);
        }

        char right_hint[96];
        snprintf(right_hint, sizeof(right_hint),
                 "Sel: 0x%06X | F1-F4: Modos | F5-F8: ASCII/HEX/BIN/DEC", app->selected);
        float rw = ui_label_width(app->ui, right_hint, 0);
        ui_label(app->ui, W - rw - 14.0f, H - 24.0f, right_hint, COL_TEXT_MUTED, 0);

        SDL_RenderPresent(app->ren);
    }

    if (app->job_running) {
        SDL_LockMutex(app->job_mutex);
        app->job_cancel = true;
        SDL_UnlockMutex(app->job_mutex);
        SDL_WaitThread(app->job_thread, NULL);
    }

    free(app->buf);
    free(app->modified);
    free(app->mismatch);
    free(app->job_buf);
    free(app->job_mismatch);

    SDL_StopTextInput(app->window);
    SDL_DestroyMutex(app->job_mutex);
    SDL_DestroyMutex(app->dlg_mutex);
    usb_dev_destroy(app->usb);
    ui_destroy(app->ui);
    SDL_DestroyRenderer(app->ren);
    SDL_DestroyWindow(app->window);
    free(app);

    TTF_Quit();
    SDL_Quit();
    return 0;
}
