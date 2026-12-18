/* The large LCD lettering and Voice first HOME layout. */
#include "home_lcd_font.inc"

/* Large names are drawn on the flat green strip. Preblend the 4-bit
 * glyph coverage into the strip's RGB565 palette. */
#define LCD_BLEND_CHANNEL(shift, mask, a) \
    (((((FMPM_LCD_INK >> (shift)) & (mask)) * (a) + \
       ((FMPM_LCD_GREEN >> (shift)) & (mask)) * (15u - (a))) / 15u) << (shift))
#define LCD_NAME_SHADE(a) \
    (LCD_BLEND_CHANNEL(11, 31u, a) | LCD_BLEND_CHANNEL(5, 63u, a) | LCD_BLEND_CHANNEL(0, 31u, a))
static const uint16_t fmpm_home_shades[16] = {
    LCD_NAME_SHADE(0), LCD_NAME_SHADE(1), LCD_NAME_SHADE(2), LCD_NAME_SHADE(3),
    LCD_NAME_SHADE(4), LCD_NAME_SHADE(5), LCD_NAME_SHADE(6), LCD_NAME_SHADE(7),
    LCD_NAME_SHADE(8), LCD_NAME_SHADE(9), LCD_NAME_SHADE(10), LCD_NAME_SHADE(11),
    LCD_NAME_SHADE(12), LCD_NAME_SHADE(13), LCD_NAME_SHADE(14), LCD_NAME_SHADE(15),
};
#undef LCD_NAME_SHADE
#undef LCD_BLEND_CHANNEL

static void fmpm_draw_lcd_large(const char *name, int y_start, int top, unsigned rows)
{
    enum { ADVANCE = 27 };
    if (top + (int)rows <= y_start)
        return;
    for (unsigned i = 0; i < 8u && name[i]; ++i) {
        unsigned ch = (uint8_t)name[i];
        if (ch < 32 || ch > 126)
            ch = '?';
        const struct fmpm_home_glyph *glyph = &fmpm_home_glyphs[ch - 32];
        const uint8_t *runs = fmpm_home_font + glyph->offset;
        const int x = 13 + (int)i * ADVANCE + glyph->left;
        int y = y_start + (int)glyph->top - top;
        int end = y + glyph->height;
        if (end <= 0)
            continue;
        while (y < end && y < (int)rows) {
            unsigned first = *runs;
            int height = 1;
            /* At a scanline boundary, 0x81–0x8f repeats the next row. */
            if (first > 0x80u && first <= 0x8fu) {
                height += first & 15u;
                ++runs;
            }
            for (unsigned col = 0; col < glyph->width;) {
                unsigned run = *runs++;
                unsigned length = (run & 15u) + 1u;
                unsigned coverage = run >> 4;
                if (y + height > 0 && coverage)
                    cv_rect(x + (int)col, y, (int)length, height, fmpm_home_shades[coverage]);
                col += length;
            }
            y += height;
        }
    }
}

static void fmpm_draw_lcd_name(const char *name, int top, unsigned rows)
{
    fmpm_draw_lcd_large(name, 45, top, rows);
}

static void fmpm_draw_home_patch(const struct fmpm_panel_view *view, int top, unsigned rows)
{
    static const char *const banks[] = {
        "BANK 1", "BANK 2", "CUSTOM",
#if FMPM_WINDLIST_COUNT
        [FMPM_WINDLIST_BANK] = "BANK 3",
#endif
        [FMPM_INTERNAL_BANK] = "INTERNAL",
    };
    char program[] = "PGM 000";
    unsigned number = (unsigned)view->program + 1u;
    program[4] += number / 100u;
    program[5] += number / 10u % 10u;
    program[6] += number % 10u;
    cv_text(13, 13 - top, &FONT_M, banks[view->bank < sizeof banks / sizeof banks[0] ? view->bank : 0], FMPM_LCD_INK);
    cv_text(227 - text_w(&FONT_M, program), 13 - top, &FONT_M, program, FMPM_LCD_INK);
    cv_rect(13, 42 - top, 214, 1, FMPM_LCD_RULE);
    cv_rect(13, 119 - top, 214, 1, FMPM_LCD_RULE);
    if (view->failed)
        cv_text(13, 58 - top, &FONT_M, "SYNTH ERROR", FMPM_LCD_INK);
    else
        fmpm_draw_lcd_name(view->name, top, rows);
}

static void fmpm_draw_home_status(int top)
{
    cv_rect(13, 61 - top, 214, 1, FMPM_LCD_RULE);
    if (fmpm_custom_ready)
        cv_text(13, 63 - top, &FONT_M, "Saving Custom", FMPM_LCD_INK);
    else if (fmpm_ui.custom_result == FMPM_SAVE_FAILED)
        cv_text(13, 63 - top, &FONT_M, fmpm_ui.internal_save ? "Internal save failed" : "Custom save failed", FMPM_LCD_INK);
    else if (fmpm_ui.custom_result == FMPM_SAVE_OK)
        cv_text(13, 63 - top, &FONT_M, fmpm_ui.internal_save ? "Internal saved" : "Custom saved", FMPM_LCD_INK);
}
