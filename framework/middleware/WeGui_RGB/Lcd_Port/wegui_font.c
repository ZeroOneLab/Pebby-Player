/**
 * @file wegui_font.c
 * @brief Fixed-offset BMP glyph reads; drawing only looks in page-owned RAM.
 */
#include "wegui_font.h"

#include <string.h>
#include "error_code.h"
#define LOG_TAG "wegui_font"
#include "log_svc.h"
#include "os_svc.h"
#include "event_svc.h"
#include "fs_svc.h"
#include "fs_vol_svc.h"
#include "lcd_driver.h"

/* Header <8sHHI>: magic, width, height, slot count; then 65536 x 24 bytes.
 * Offset = sizeof(header) + Unicode BMP codepoint * 24. Missing slots hold a box.
 */
static const uint8_t s_header[16] = {
    'P','E','B','B','M','P','1','2', 12,0,12,0, 0,0,1,0
};
#define FONT_GLYPH_BYTES 24u
#define FONT_SLOT_COUNT 0x10000u
#define FONT_READ_BATCH 4u

typedef struct {
    uint16_t codepoint;
    uint8_t bitmap[FONT_GLYPH_BYTES];
} font_glyph_t;

static char s_drive[3], s_path[64];
static uint8_t s_ready, s_available, s_bound_count;
static volatile uint32_t s_media_epoch;
static uint32_t s_handled_epoch, s_revision = 1;
static const wegui_font_text_t *s_bound;

static const uint8_t *lookup_cached(uint16_t codepoint)
{
    uint8_t i;
    uint16_t j;
    if (!s_available || s_media_epoch != s_handled_epoch) return NULL;
    for (i = 0; i < s_bound_count; i++) {
        const font_glyph_t *glyphs = s_bound[i].storage;
        if (s_bound[i].revision != s_revision) continue;
        for (j = 0; j < s_bound[i].glyph_count; j++)
            if (glyphs[j].codepoint == codepoint) return glyphs[j].bitmap;
    }
    return NULL;
}

static void media_changed(event_type_t type, const void *data,
                          uint32_t size, void *user_data)
{
    (void)type;
    (void)user_data;
    if (data && size >= sizeof(s_drive) && memcmp(data, s_drive, sizeof(s_drive)) == 0)
        s_media_epoch++;
}

void wegui_font_bind(const wegui_font_text_t *caches, uint8_t count)
{
    s_bound = caches;
    s_bound_count = caches ? count : 0;
}

void wegui_font_text_clear(wegui_font_text_t *cache)
{
    if (!cache) return;
    os_svc_free(cache->storage);
    memset(cache, 0, sizeof(*cache));
}

static int load_glyphs(font_glyph_t *glyphs, uint16_t count)
{
    fs_read_span_t spans[FONT_READ_BATCH];
    uint16_t at = 0;
    uint8_t batch;
    int rc;

    while (at < count) {
        batch = 0;
        while (at < count && batch < FONT_READ_BATCH) {
            spans[batch].offset = sizeof(s_header) +
                                  (uint32_t)glyphs[at].codepoint * FONT_GLYPH_BYTES;
            spans[batch].buffer = glyphs[at].bitmap;
            spans[batch++].size = FONT_GLYPH_BYTES;
            at++;
        }
        rc = fs_svc_read_spans(s_path, spans, batch);
        if (rc != ERR_OK) return rc;
    }
    return ERR_OK;
}

int wegui_font_text_update(wegui_font_text_t *cache, const char *text)
{
    const char *p;
    font_glyph_t *glyphs;
    uint32_t epoch = s_media_epoch;
    uint16_t possible = 0, codepoint, i;
    int rc;

    if (!cache || !text) return ERR_PARAM;
    if (strlen(text) >= sizeof(cache->text)) return ERR_RANGE;
    if (cache->revision == s_revision && strcmp(cache->text, text) == 0) return ERR_OK;
    if (s_available && epoch == s_handled_epoch) {
        p = text;
        while (*p) {
            codepoint = lcd_utf8_decode(&p);
            if (codepoint >= 0x80u && !lcd_get_builtin_glyph(codepoint)) possible++;
        }
    }
    memmove(cache->text, text, strlen(text) + 1u);
    cache->glyph_count = 0;
    cache->revision = s_revision;
    if (!possible) {
        os_svc_free(cache->storage);
        cache->storage = NULL;
        cache->capacity = 0;
        return ERR_OK;
    }
    if (possible > cache->capacity) {
        os_svc_free(cache->storage);
        cache->storage = os_svc_malloc((uint32_t)possible * sizeof(font_glyph_t));
        cache->capacity = cache->storage ? possible : 0;
        if (!cache->storage) return ERR_NO_MEM;
    }
    glyphs = cache->storage;
    p = cache->text;
    while (*p) {
        codepoint = lcd_utf8_decode(&p);
        if (codepoint < 0x80u || lcd_get_builtin_glyph(codepoint)) continue;
        for (i = 0; i < cache->glyph_count; i++)
            if (glyphs[i].codepoint == codepoint) break;
        if (i == cache->glyph_count) glyphs[cache->glyph_count++].codepoint = codepoint;
    }
    rc = load_glyphs(glyphs, cache->glyph_count);
    if (rc == ERR_OK && epoch != s_media_epoch) rc = ERR_NOT_READY;
    if (rc != ERR_OK) {
        s_available = 0;
        s_revision++;
        LOG_W("SD font read failed: %d; using built-in glyphs", rc);
        os_svc_free(cache->storage);
        cache->storage = NULL;
        cache->capacity = cache->glyph_count = 0;
        cache->revision = s_revision;
    }
    return rc;
}

int wegui_font_init(const char *drive, const char *path)
{
    int rc;
    if (!drive || !path || strlen(drive) != 2 || drive[1] != ':' ||
        strlen(path) >= sizeof(s_path) || strncmp(path, drive, 2) != 0 ||
        path[2] != '/') return ERR_PARAM;
    if (s_drive[0]) return ERR_EXIST;
    strcpy(s_drive, drive);
    strcpy(s_path, path);
    rc = event_svc_subscribe(EVENT_VOL_INSERTED, media_changed, NULL);
    if (rc == ERR_OK) {
        rc = event_svc_subscribe(EVENT_VOL_REMOVED, media_changed, NULL);
        if (rc != ERR_OK) event_svc_unsubscribe(EVENT_VOL_INSERTED, media_changed);
    }
    if (rc != ERR_OK) { s_drive[0] = '\0'; return rc; }
    lcd_set_glyph_lookup(lookup_cached);
    s_media_epoch = 1;
    return ERR_OK;
}

void wegui_font_poll(void)
{
    uint8_t present, ready, header[sizeof(s_header)], tail[FONT_GLYPH_BYTES];
    uint32_t epoch;
    fs_read_span_t spans[2];
    int rc;

    if (!s_drive[0]) return;
    epoch = s_media_epoch;
    rc = fs_vol_svc_get_state(s_drive, &present, &ready);
    if (rc == ERR_BUSY) return;
    if (rc != ERR_OK) ready = 0;
    if (ready == s_ready && epoch == s_handled_epoch) return;
    s_ready = ready;
    s_handled_epoch = epoch;
    s_available = 0;
    s_revision++;
    if (!ready) return;
    spans[0].offset = 0;
    spans[0].buffer = header;
    spans[0].size = sizeof(header);
    /* Read the last slot once as well, so a truncated resource is rejected. */
    spans[1].offset = sizeof(s_header) + (FONT_SLOT_COUNT - 1u) * FONT_GLYPH_BYTES;
    spans[1].buffer = tail;
    spans[1].size = sizeof(tail);
    rc = fs_svc_read_spans(s_path, spans, 2);
    if (rc == ERR_OK && memcmp(header, s_header, sizeof(header)) != 0) rc = ERR_FS_CORRUPT;
    if (rc == ERR_OK && epoch != s_media_epoch) rc = ERR_NOT_READY;
    if (rc == ERR_OK) {
        s_available = 1;
        LOG_I("SD BMP font ready");
    } else {
        LOG_W("SD font unavailable: %d; using built-in glyphs", rc);
    }
}
