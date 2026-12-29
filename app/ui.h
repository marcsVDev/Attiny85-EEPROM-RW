#ifndef EEPROM_UI_H
#define EEPROM_UI_H

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdbool.h>
#include <stdint.h>

/* Modern Dark Engineering Palette */
static const SDL_Color COL_BG          = {  14,  17,  23, 255 };
static const SDL_Color COL_HEADER      = {  20,  25,  34, 255 };
static const SDL_Color COL_TOOLBAR     = {  24,  30,  41, 255 };
static const SDL_Color COL_SURFACE     = {  22,  27,  36, 255 };
static const SDL_Color COL_CARD        = {  28,  35,  47, 255 };
static const SDL_Color COL_CELL        = {  25,  31,  42, 255 };
static const SDL_Color COL_CELL_ALT    = {  30,  37,  50, 255 };
static const SDL_Color COL_CELL_HOVER  = {  38,  49,  68, 255 };
static const SDL_Color COL_CELL_SEL    = {  22,  78,  99, 255 };
static const SDL_Color COL_CELL_MOD    = {  68,  48,  18, 255 };
static const SDL_Color COL_CELL_ERR    = {  85,  24,  30, 255 };
static const SDL_Color COL_CELL_ASCII  = {  20,  46,  48, 255 };

static const SDL_Color COL_BORDER      = {  45,  56,  74, 255 };
static const SDL_Color COL_BORDER_HI   = {  56, 189, 248, 255 };
static const SDL_Color COL_BTN         = {  34,  43,  58, 255 };
static const SDL_Color COL_BTN_HOVER   = {  46,  59,  80, 255 };
static const SDL_Color COL_BTN_ACTIVE  = {  14, 116, 144, 255 };
static const SDL_Color COL_BTN_PRIMARY = {   8, 145, 178, 255 };
static const SDL_Color COL_BTN_PRIM_HI = {  14, 165, 200, 255 };
static const SDL_Color COL_BTN_DANGER  = { 153,  27,  27, 255 };
static const SDL_Color COL_BTN_DANG_HI = { 185,  28,  28, 255 };
static const SDL_Color COL_BTN_DIS     = {  26,  31,  40, 255 };

static const SDL_Color COL_TEXT        = { 230, 237, 243, 255 };
static const SDL_Color COL_TEXT_DIM    = { 139, 148, 158, 255 };
static const SDL_Color COL_TEXT_MUTED  = {  90, 102, 118, 255 };
static const SDL_Color COL_ACCENT      = {  56, 189, 248, 255 };
static const SDL_Color COL_GREEN       = {  52, 211, 153, 255 };
static const SDL_Color COL_AMBER       = { 251, 191,  36, 255 };
static const SDL_Color COL_RED         = { 248, 113, 113, 255 };
static const SDL_Color COL_PURPLE      = { 167, 139, 250, 255 };

typedef struct UiCtx UiCtx;

typedef enum {
    BTN_NORMAL = 0,
    BTN_PRIMARY,
    BTN_ACTIVE,
    BTN_DANGER
} BtnStyle;

UiCtx *ui_create(SDL_Renderer *renderer);
void   ui_destroy(UiCtx *ui);

/* Begin frame updates mouse & cache tick */
void   ui_begin_frame(UiCtx *ui, float mx, float my, bool mouse_down, bool mouse_clicked);

/* Geometry helpers */
bool   ui_point_in_rect(float x, float y, SDL_FRect r);
void   ui_fill_rect(UiCtx *ui, SDL_FRect r, SDL_Color c);
void   ui_stroke_rect(UiCtx *ui, SDL_FRect r, SDL_Color c);
void   ui_hline(UiCtx *ui, float x1, float x2, float y, SDL_Color c);
void   ui_vline(UiCtx *ui, float x, float y1, float y2, SDL_Color c);

/* Fast atlas-backed monospace text (ASCII 0x20..0x7E) */
float  ui_mono_char_w(const UiCtx *ui, bool small);
float  ui_mono_line_h(const UiCtx *ui, bool small);
void   ui_mono_text(UiCtx *ui, float x, float y, const char *s, SDL_Color c, bool small);
void   ui_mono_text_centered(UiCtx *ui, SDL_FRect r, const char *s, SDL_Color c, bool small);

/* Cached UTF-8 UI labels (supports Portuguese accents) */
void   ui_label(UiCtx *ui, float x, float y, const char *utf8, SDL_Color c, int size_tier);
void   ui_label_centered(UiCtx *ui, SDL_FRect r, const char *utf8, SDL_Color c, int size_tier);
float  ui_label_width(UiCtx *ui, const char *utf8, int size_tier);
/* size_tier: 0 = small (12px), 1 = normal (14px), 2 = title (16px bold) */

/* Widgets */
bool   ui_button(UiCtx *ui, SDL_FRect r, const char *label, BtnStyle style, bool disabled);
bool   ui_tab(UiCtx *ui, SDL_FRect r, const char *label, bool active);
void   ui_card_begin(UiCtx *ui, SDL_FRect r, const char *title);
void   ui_badge(UiCtx *ui, SDL_FRect r, const char *label, SDL_Color bg, SDL_Color fg);
void   ui_progress_bar(UiCtx *ui, SDL_FRect r, float fraction, const char *overlay_text);

#endif /* EEPROM_UI_H */
