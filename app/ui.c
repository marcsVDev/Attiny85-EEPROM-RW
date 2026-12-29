#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ATLAS_FIRST 32
#define ATLAS_LAST  126
#define ATLAS_COUNT (ATLAS_LAST - ATLAS_FIRST + 1)

#define LABEL_CACHE_SIZE 256

typedef struct {
    SDL_Texture *tex;
    float        cell_w;
    float        cell_h;
    float        glyph_w[ATLAS_COUNT];
    float        glyph_h[ATLAS_COUNT];
} MonoAtlas;

typedef struct {
    uint64_t     hash;
    int          tier;
    char         text[128];
    SDL_Texture *tex;
    float        w;
    float        h;
    uint32_t     last_used;
} LabelCacheEntry;

struct UiCtx {
    SDL_Renderer    *ren;
    TTF_Font        *font_ui_sm;
    TTF_Font        *font_ui_md;
    TTF_Font        *font_ui_lg;
    TTF_Font        *font_mono_md;
    TTF_Font        *font_mono_sm;

    MonoAtlas        atlas_md;
    MonoAtlas        atlas_sm;

    LabelCacheEntry  cache[LABEL_CACHE_SIZE];
    uint32_t         frame_tick;

    float            mx;
    float            my;
    bool             mouse_down;
    bool             mouse_clicked;
};

static const char *find_first_font(const char *const *candidates) {
    for (int i = 0; candidates[i] != NULL; i++) {
        FILE *f = fopen(candidates[i], "rb");
        if (f) {
            fclose(f);
            return candidates[i];
        }
    }
    return NULL;
}

static TTF_Font *open_font_candidates(const char *const *candidates, float pt) {
    const char *path = find_first_font(candidates);
    if (!path) return NULL;
    return TTF_OpenFont(path, pt);
}

static bool build_mono_atlas(SDL_Renderer *ren, TTF_Font *font, MonoAtlas *atlas) {
    if (!font) return false;

    int max_w = 8;
    int max_h = 14;
    SDL_Surface *glyphs[ATLAS_COUNT] = {0};
    SDL_Color white = {255, 255, 255, 255};

    for (int i = 0; i < ATLAS_COUNT; i++) {
        char ch[2] = { (char)(ATLAS_FIRST + i), '\0' };
        SDL_Surface *s = TTF_RenderText_Blended(font, ch, 1, white);
        glyphs[i] = s;
        if (s) {
            if (s->w > max_w) max_w = s->w;
            if (s->h > max_h) max_h = s->h;
            atlas->glyph_w[i] = (float)s->w;
            atlas->glyph_h[i] = (float)s->h;
        }
    }

    int cell_w = max_w + 1;
    int cell_h = max_h + 1;
    atlas->cell_w = (float)max_w;
    atlas->cell_h = (float)max_h;

    SDL_Surface *sheet = SDL_CreateSurface(cell_w * ATLAS_COUNT, cell_h, SDL_PIXELFORMAT_RGBA32);
    if (!sheet) {
        for (int i = 0; i < ATLAS_COUNT; i++) {
            if (glyphs[i]) SDL_DestroySurface(glyphs[i]);
        }
        return false;
    }

    SDL_ClearSurface(sheet, 0.0f, 0.0f, 0.0f, 0.0f);
    for (int i = 0; i < ATLAS_COUNT; i++) {
        if (!glyphs[i]) continue;
        SDL_Rect dst = { i * cell_w, 0, glyphs[i]->w, glyphs[i]->h };
        SDL_BlitSurface(glyphs[i], NULL, sheet, &dst);
        SDL_DestroySurface(glyphs[i]);
    }

    atlas->tex = SDL_CreateTextureFromSurface(ren, sheet);
    SDL_DestroySurface(sheet);
    if (atlas->tex) {
        SDL_SetTextureBlendMode(atlas->tex, SDL_BLENDMODE_BLEND);
    }
    return atlas->tex != NULL;
}

UiCtx *ui_create(SDL_Renderer *renderer) {
    UiCtx *ui = (UiCtx *)calloc(1, sizeof(UiCtx));
    if (!ui) return NULL;
    ui->ren = renderer;

    static const char *const SANS_REG[] = {
        "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/TTF/Hack-Regular.ttf",
        NULL
    };
    static const char *const MONO_REG[] = {
        "/usr/share/fonts/TTF/Hack-Regular.ttf",
        "/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf",
        "/usr/share/fonts/noto/NotoSansMono-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/gnu-free/FreeMono.otf",
        NULL
    };
    static const char *const MONO_BOLD[] = {
        "/usr/share/fonts/TTF/Hack-Bold.ttf",
        "/usr/share/fonts/Adwaita/AdwaitaMono-Bold.ttf",
        "/usr/share/fonts/noto/NotoSansMono-Bold.ttf",
        "/usr/share/fonts/TTF/Hack-Regular.ttf",
        NULL
    };

    ui->font_ui_sm   = open_font_candidates(SANS_REG, 12.0f);
    ui->font_ui_md   = open_font_candidates(SANS_REG, 14.0f);
    ui->font_ui_lg   = open_font_candidates(MONO_BOLD, 16.0f);
    ui->font_mono_md = open_font_candidates(MONO_REG, 14.0f);
    ui->font_mono_sm = open_font_candidates(MONO_REG, 11.5f);

    if (!ui->font_mono_md) ui->font_mono_md = ui->font_ui_md;
    if (!ui->font_mono_sm) ui->font_mono_sm = ui->font_ui_sm;
    if (!ui->font_ui_lg)   ui->font_ui_lg   = ui->font_ui_md;

    build_mono_atlas(renderer, ui->font_mono_md, &ui->atlas_md);
    build_mono_atlas(renderer, ui->font_mono_sm, &ui->atlas_sm);

    return ui;
}

void ui_destroy(UiCtx *ui) {
    if (!ui) return;
    if (ui->atlas_md.tex) SDL_DestroyTexture(ui->atlas_md.tex);
    if (ui->atlas_sm.tex) SDL_DestroyTexture(ui->atlas_sm.tex);

    for (int i = 0; i < LABEL_CACHE_SIZE; i++) {
        if (ui->cache[i].tex) SDL_DestroyTexture(ui->cache[i].tex);
    }

    if (ui->font_ui_sm)   TTF_CloseFont(ui->font_ui_sm);
    if (ui->font_ui_md)   TTF_CloseFont(ui->font_ui_md);
    if (ui->font_ui_lg)   TTF_CloseFont(ui->font_ui_lg);
    if (ui->font_mono_md) TTF_CloseFont(ui->font_mono_md);
    if (ui->font_mono_sm) TTF_CloseFont(ui->font_mono_sm);
    free(ui);
}

void ui_begin_frame(UiCtx *ui, float mx, float my, bool mouse_down, bool mouse_clicked) {
    ui->mx = mx;
    ui->my = my;
    ui->mouse_down = mouse_down;
    ui->mouse_clicked = mouse_clicked;
    ui->frame_tick++;
}

bool ui_point_in_rect(float x, float y, SDL_FRect r) {
    return x >= r.x && x < (r.x + r.w) && y >= r.y && y < (r.y + r.h);
}

void ui_fill_rect(UiCtx *ui, SDL_FRect r, SDL_Color c) {
    SDL_SetRenderDrawColor(ui->ren, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(ui->ren, &r);
}

void ui_stroke_rect(UiCtx *ui, SDL_FRect r, SDL_Color c) {
    SDL_SetRenderDrawColor(ui->ren, c.r, c.g, c.b, c.a);
    SDL_RenderRect(ui->ren, &r);
}

void ui_hline(UiCtx *ui, float x1, float x2, float y, SDL_Color c) {
    SDL_SetRenderDrawColor(ui->ren, c.r, c.g, c.b, c.a);
    SDL_RenderLine(ui->ren, x1, y, x2, y);
}

void ui_vline(UiCtx *ui, float x, float y1, float y2, SDL_Color c) {
    SDL_SetRenderDrawColor(ui->ren, c.r, c.g, c.b, c.a);
    SDL_RenderLine(ui->ren, x, y1, x, y2);
}

float ui_mono_char_w(const UiCtx *ui, bool small) {
    return small ? ui->atlas_sm.cell_w : ui->atlas_md.cell_w;
}

float ui_mono_line_h(const UiCtx *ui, bool small) {
    return small ? ui->atlas_sm.cell_h : ui->atlas_md.cell_h;
}

void ui_mono_text(UiCtx *ui, float x, float y, const char *s, SDL_Color c, bool small) {
    if (!s || !*s) return;
    const MonoAtlas *a = small ? &ui->atlas_sm : &ui->atlas_md;
    if (!a->tex) return;

    SDL_SetTextureColorMod(a->tex, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(a->tex, c.a);

    float stride = a->cell_w + 1.0f;
    float cx = x;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char ch = *p;
        if (ch >= ATLAS_FIRST && ch <= ATLAS_LAST) {
            int idx = ch - ATLAS_FIRST;
            SDL_FRect src = { (float)idx * stride, 0.0f, a->glyph_w[idx], a->glyph_h[idx] };
            SDL_FRect dst = { cx, y, a->glyph_w[idx], a->glyph_h[idx] };
            SDL_RenderTexture(ui->ren, a->tex, &src, &dst);
        }
        cx += a->cell_w;
    }
}

void ui_mono_text_centered(UiCtx *ui, SDL_FRect r, const char *s, SDL_Color c, bool small) {
    if (!s || !*s) return;
    float tw = (float)strlen(s) * ui_mono_char_w(ui, small);
    float th = ui_mono_line_h(ui, small);
    float x = r.x + (r.w - tw) * 0.5f;
    float y = r.y + (r.h - th) * 0.5f;
    ui_mono_text(ui, x, y, s, c, small);
}

static uint64_t fnv1a_hash(const char *s, int tier) {
    uint64_t h = 1469598103934665603ULL ^ (uint64_t)tier;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 1099511628211ULL;
    }
    return h;
}

static TTF_Font *tier_font(UiCtx *ui, int tier) {
    if (tier == 0) return ui->font_ui_sm ? ui->font_ui_sm : ui->font_ui_md;
    if (tier == 2) return ui->font_ui_lg ? ui->font_ui_lg : ui->font_ui_md;
    return ui->font_ui_md;
}

static LabelCacheEntry *get_cached_label(UiCtx *ui, const char *utf8, int tier) {
    if (!utf8 || !*utf8) return NULL;
    uint64_t h = fnv1a_hash(utf8, tier);

    int empty_slot = -1;
    int oldest_slot = 0;
    uint32_t oldest_tick = UINT32_MAX;

    for (int i = 0; i < LABEL_CACHE_SIZE; i++) {
        LabelCacheEntry *e = &ui->cache[i];
        if (e->tex && e->hash == h && e->tier == tier && strncmp(e->text, utf8, sizeof(e->text) - 1) == 0) {
            e->last_used = ui->frame_tick;
            return e;
        }
        if (!e->tex && empty_slot < 0) {
            empty_slot = i;
        }
        if (e->tex && e->last_used < oldest_tick) {
            oldest_tick = e->last_used;
            oldest_slot = i;
        }
    }

    int slot = (empty_slot >= 0) ? empty_slot : oldest_slot;
    LabelCacheEntry *e = &ui->cache[slot];
    if (e->tex) {
        SDL_DestroyTexture(e->tex);
        e->tex = NULL;
    }

    TTF_Font *f = tier_font(ui, tier);
    if (!f) return NULL;

    SDL_Color white = {255, 255, 255, 255};
    SDL_Surface *surf = TTF_RenderText_Blended(f, utf8, 0, white);
    if (!surf) return NULL;

    e->tex = SDL_CreateTextureFromSurface(ui->ren, surf);
    e->w = (float)surf->w;
    e->h = (float)surf->h;
    SDL_DestroySurface(surf);
    if (!e->tex) return NULL;

    SDL_SetTextureBlendMode(e->tex, SDL_BLENDMODE_BLEND);
    e->hash = h;
    e->tier = tier;
    snprintf(e->text, sizeof(e->text), "%s", utf8);
    e->last_used = ui->frame_tick;
    return e;
}

void ui_label(UiCtx *ui, float x, float y, const char *utf8, SDL_Color c, int size_tier) {
    LabelCacheEntry *e = get_cached_label(ui, utf8, size_tier);
    if (!e || !e->tex) return;
    SDL_SetTextureColorMod(e->tex, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(e->tex, c.a);
    SDL_FRect dst = { x, y, e->w, e->h };
    SDL_RenderTexture(ui->ren, e->tex, NULL, &dst);
}

void ui_label_centered(UiCtx *ui, SDL_FRect r, const char *utf8, SDL_Color c, int size_tier) {
    LabelCacheEntry *e = get_cached_label(ui, utf8, size_tier);
    if (!e || !e->tex) return;
    SDL_SetTextureColorMod(e->tex, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(e->tex, c.a);
    SDL_FRect dst = {
        r.x + (r.w - e->w) * 0.5f,
        r.y + (r.h - e->h) * 0.5f,
        e->w,
        e->h
    };
    SDL_RenderTexture(ui->ren, e->tex, NULL, &dst);
}

float ui_label_width(UiCtx *ui, const char *utf8, int size_tier) {
    LabelCacheEntry *e = get_cached_label(ui, utf8, size_tier);
    return e ? e->w : 0.0f;
}

bool ui_button(UiCtx *ui, SDL_FRect r, const char *label, BtnStyle style, bool disabled) {
    bool hover = !disabled && ui_point_in_rect(ui->mx, ui->my, r);
    SDL_Color bg = COL_BTN;
    SDL_Color bd = COL_BORDER;
    SDL_Color fg = COL_TEXT;

    if (disabled) {
        bg = COL_BTN_DIS;
        fg = COL_TEXT_MUTED;
    } else if (style == BTN_PRIMARY) {
        bg = hover ? COL_BTN_PRIM_HI : COL_BTN_PRIMARY;
        bd = COL_ACCENT;
    } else if (style == BTN_ACTIVE) {
        bg = COL_BTN_ACTIVE;
        bd = COL_ACCENT;
    } else if (style == BTN_DANGER) {
        bg = hover ? COL_BTN_DANG_HI : COL_BTN_DANGER;
        bd = COL_RED;
    } else if (hover) {
        bg = COL_BTN_HOVER;
        bd = COL_BORDER_HI;
    }

    ui_fill_rect(ui, r, bg);
    ui_stroke_rect(ui, r, bd);
    ui_label_centered(ui, r, label, fg, 1);

    return hover && ui->mouse_clicked;
}

bool ui_tab(UiCtx *ui, SDL_FRect r, const char *label, bool active) {
    bool hover = ui_point_in_rect(ui->mx, ui->my, r);
    SDL_Color bg = active ? COL_CARD : (hover ? COL_BTN : COL_TOOLBAR);
    SDL_Color fg = active ? COL_ACCENT : (hover ? COL_TEXT : COL_TEXT_DIM);

    ui_fill_rect(ui, r, bg);
    ui_stroke_rect(ui, r, active ? COL_BORDER_HI : COL_BORDER);
    if (active) {
        SDL_FRect bar = { r.x + 1.0f, r.y + r.h - 3.0f, r.w - 2.0f, 3.0f };
        ui_fill_rect(ui, bar, COL_ACCENT);
    }
    ui_label_centered(ui, r, label, fg, 1);
    return hover && ui->mouse_clicked;
}

void ui_card_begin(UiCtx *ui, SDL_FRect r, const char *title) {
    ui_fill_rect(ui, r, COL_CARD);
    ui_stroke_rect(ui, r, COL_BORDER);
    if (title && *title) {
        SDL_FRect hdr = { r.x + 1.0f, r.y + 1.0f, r.w - 2.0f, 26.0f };
        ui_fill_rect(ui, hdr, COL_HEADER);
        ui_hline(ui, r.x, r.x + r.w, r.y + 27.0f, COL_BORDER);
        ui_label(ui, r.x + 10.0f, r.y + 5.0f, title, COL_ACCENT, 1);
    }
}

void ui_badge(UiCtx *ui, SDL_FRect r, const char *label, SDL_Color bg, SDL_Color fg) {
    ui_fill_rect(ui, r, bg);
    ui_stroke_rect(ui, r, fg);
    ui_label_centered(ui, r, label, fg, 0);
}

void ui_progress_bar(UiCtx *ui, SDL_FRect r, float fraction, const char *overlay_text) {
    if (fraction < 0.0f) fraction = 0.0f;
    if (fraction > 1.0f) fraction = 1.0f;
    ui_fill_rect(ui, r, COL_BG);
    if (fraction > 0.0f) {
        SDL_FRect fill = { r.x + 1.0f, r.y + 1.0f, (r.w - 2.0f) * fraction, r.h - 2.0f };
        ui_fill_rect(ui, fill, COL_BTN_PRIMARY);
    }
    ui_stroke_rect(ui, r, COL_BORDER);
    if (overlay_text && *overlay_text) {
        ui_label_centered(ui, r, overlay_text, COL_TEXT, 0);
    }
}
