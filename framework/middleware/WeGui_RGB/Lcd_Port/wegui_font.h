/**
 * @file wegui_font.h
 * @brief Page-owned text caches for the read-only SD BMP font.
 */
#ifndef WEGUI_FONT_H
#define WEGUI_FONT_H

#include <stdint.h>

#define WEGUI_FONT_TEXT_BYTES 128u /* Includes the terminating NUL. */

/* Zero-initialize; update, bind and clear only in the UI task. */
typedef struct {
    void *storage;
    uint32_t revision;
    uint16_t capacity;
    uint16_t glyph_count;
    char text[WEGUI_FONT_TEXT_BYTES];
} wegui_font_text_t;

/** @brief Bind the SD font path once after LCD/events init; no task or persistent fd.
 *  @retval ERR_OK bound; ERR_PARAM invalid path; ERR_EXIST already bound;
 *          other negative values indicate event subscription failure.
 */
int wegui_font_init(const char *drive, const char *path);
/** @brief Check the font on volume changes; call before page preparation, not drawing.
 *  @note Does not register or rebuild text caches. Pages call text_update themselves.
 */
void wegui_font_poll(void);
/** @brief Copy UTF-8 text and prepare its unique non-built-in BMP glyphs.
 *  @param cache Page-owned, zero-initialized cache.
 *  @param text NUL-terminated UTF-8, at most WEGUI_FONT_TEXT_BYTES-1 bytes.
 *  @retval ERR_OK prepared or using built-in/placeholder fallback; ERR_RANGE too long;
 *          ERR_NO_MEM allocation failed; other negative values indicate read failure.
 *  @note Unchanged text/media causes no allocation or I/O. Failed preparation is
 *        retried only after text/media changes. Out-of-BMP text uses a placeholder.
 */
int wegui_font_text_update(wegui_font_text_t *cache, const char *text);
/** @brief Free a page's glyphs and clear its snapshot; safe on an empty cache. */
void wegui_font_text_clear(wegui_font_text_t *cache);
/** @brief Select a page's contiguous cache array for drawing; NULL/0 unbinds it.
 *  @note RAM-only. Caches must remain alive until unbound; no registration/ownership
 *        transfer occurs. A player may select one field before drawing that field.
 */
void wegui_font_bind(const wegui_font_text_t *caches, uint8_t count);

#endif
