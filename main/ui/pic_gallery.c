// F10/F11: see pic_gallery.h.
#include "pic_gallery.h"
#include <string.h>
#include "esp_heap_caps.h"

#define COLS    3
#define HEAD_H  64
#define CELL_H  (PIC_THUMB_H + 38)

static lv_obj_t *s_root, *s_canvas[PIC_GALLERY_MAX];
static uint16_t *s_buf[PIC_GALLERY_MAX];
static lv_timer_t *s_timer;
static char (*s_names)[40];
static int s_n, s_loaded;
static pic_thumb_fn s_thumb;
static void (*s_picked)(int i);
static void (*s_closed)(void);

// The buffers go with the objects that show them.
static void root_deleted(lv_event_t *e)
{
    uint16_t **bufs = lv_event_get_user_data(e);
    for (int i = 0; i < PIC_GALLERY_MAX; i++) free(bufs[i]);
    free(bufs);
}

void pic_gallery_close(void)
{
    if (!s_root) return;
    lv_timer_delete(s_timer);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_delete_async(s_root);        // we may be inside one of its events
    s_root = NULL;
}

// One thumbnail per tick: the card is slow and this is the LVGL task.
static void load_cb(lv_timer_t *t)
{
    (void)t;
    if (s_loaded >= s_n) { lv_timer_pause(s_timer); return; }
    const int i = s_loaded++;
    if (!s_buf[i] || !s_thumb(s_names[i], s_buf[i])) return;
    lv_obj_invalidate(s_canvas[i]);
}

static void cell_cb(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    pic_gallery_close();
    if (s_picked) s_picked(i);
}

static void close_cb(lv_event_t *e)
{
    (void)e;
    pic_gallery_close();
    if (s_closed) s_closed();
}

static lv_obj_t *plain(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x0a0e12), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

// "SSTV_20261213_162825.bmp" -> "2026-12-13 16:28", "card" -> "My card".
static void pretty(const char *name, char *out, size_t len)
{
    const char *s = strchr(name, '/');
    s = s ? s + 1 : name;
    if (!strcmp(s, "card")) { snprintf(out, len, "My card"); return; }
    const char *d = strchr(s, '_');
    if (d && strlen(d) >= 16 && d[9] == '_')
        snprintf(out, len, "%.4s-%.2s-%.2s %.2s:%.2s UTC", d + 1, d + 5, d + 7, d + 10, d + 12);
    else
        snprintf(out, len, "%.*s", (int)strcspn(s, "."), s);
}

void pic_gallery_open(lv_obj_t *parent, int w, int h, const char *title,
                      char (*names)[40], int n, pic_thumb_fn thumb,
                      void (*picked)(int i), void (*closed)(void))
{
    pic_gallery_close();
    uint16_t **bufs = heap_caps_calloc(PIC_GALLERY_MAX, sizeof *bufs, MALLOC_CAP_SPIRAM);
    if (!bufs) return;
    s_names = names;
    s_n = n < PIC_GALLERY_MAX ? n : PIC_GALLERY_MAX;
    s_thumb = thumb;
    s_picked = picked;
    s_closed = closed;
    s_loaded = 0;
    memset(s_buf, 0, sizeof s_buf);

    s_root = plain(parent, 0, 0, w, h);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_root, root_deleted, LV_EVENT_DELETE, bufs);

    lv_obj_t *t = lv_label_create(s_root);
    lv_obj_set_pos(t, 16, 16);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0xE1E1E1), 0);
    lv_label_set_text(t, title);

    lv_obj_t *c = lv_button_create(s_root);
    lv_obj_set_pos(c, w - 176, 4);
    lv_obj_set_size(c, 164, 56);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x262c34), 0);
    lv_obj_add_event_cb(c, close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *cl = lv_label_create(c);
    lv_obj_set_style_text_font(cl, &lv_font_montserrat_24, 0);
    lv_label_set_text(cl, "Close");
    lv_obj_center(cl);

    lv_obj_t *g = plain(s_root, 0, HEAD_H, w, h - HEAD_H);
    lv_obj_add_flag(g, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(g, LV_DIR_VER);
    const int gap = (w - COLS * PIC_THUMB_W) / (COLS + 1);
    for (int i = 0; i < s_n; i++) {
        const int x = gap + (i % COLS) * (PIC_THUMB_W + gap);
        const int y = 8 + (i / COLS) * CELL_H;
        s_buf[i] = bufs[i] = heap_caps_calloc(PIC_THUMB_W * PIC_THUMB_H, 2, MALLOC_CAP_SPIRAM);
        if (!s_buf[i]) { s_n = i; break; }
        s_canvas[i] = lv_canvas_create(g);
        lv_canvas_set_buffer(s_canvas[i], s_buf[i], PIC_THUMB_W, PIC_THUMB_H, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_pos(s_canvas[i], x, y);
        lv_obj_add_flag(s_canvas[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_canvas[i], cell_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        char nm[48];
        pretty(names[i], nm, sizeof nm);
        lv_obj_t *l = lv_label_create(g);
        lv_obj_set_pos(l, x, y + PIC_THUMB_H + 4);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_18, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(0x8090a0), 0);
        lv_label_set_text(l, nm);
    }
    s_timer = lv_timer_create(load_cb, 30, NULL);
}
