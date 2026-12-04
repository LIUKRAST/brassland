#include <gtk/gtk.h>
#include <stdlib.h>
#include <string.h>

#include "waybar_cffi_module.h"

const size_t wbcffi_version = 2;

#define MPRIS_PATH "/org/mpris/MediaPlayer2"
#define MPRIS_IFACE "org.mpris.MediaPlayer2"
#define PLAYER_IFACE "org.mpris.MediaPlayer2.Player"
#define POLL_MS 500

enum { E_SEEK, E_PREV, E_PLAY, E_NEXT, E_APP, E_COUNT };
enum { I_PREV, I_PLAY, I_PAUSE, I_NEXT, I_KNOB, I_APP, I_COUNT };
static const char *icon_names[I_COUNT] = {"prev", "play", "pause", "next", "knob", NULL};

typedef struct {
    GtkWidget *area, *label;
    int title_len;
    char *title;

    int k;
    int seek_w;
    int gap;
    int top;
    int line;
    int line_y;
    GdkRGBA played, rest;
    char *bus, *launch;
    GdkPixbuf *img[I_COUNT], *hover[I_COUNT];

    GDBusConnection *conn;
    guint watch, sub_props, sub_seeked, poll;
    gboolean present, playing;
    gint64 length, position;
    char *trackid;

    int hover_el, press_el;
    gboolean dragging;
    double drag_frac;
} Music;

static char *json_str(const char *v) {
    while (*v == ' ' || *v == '\n' || *v == '\t') v++;
    if (*v != '"') {
        char *s = g_strdup(v);
        return g_strstrip(s);
    }
    GString *out = g_string_new(NULL);
    for (v++; *v && *v != '"'; v++) {
        if (*v == '\\' && v[1]) {
            v++;
            switch (*v) {
                case 'n': g_string_append_c(out, '\n'); break;
                case 't': g_string_append_c(out, '\t'); break;
                default: g_string_append_c(out, *v);
            }
        } else {
            g_string_append_c(out, *v);
        }
    }
    return g_string_free(out, FALSE);
}

static GdkPixbuf *load(const char *dir, const char *name, const char *suffix) {
    char *path = g_strdup_printf("%s/%s%s.png", dir, name, suffix);
    GdkPixbuf *p = gdk_pixbuf_new_from_file(path, NULL);
    g_free(path);
    return p;
}

static int icon_w(Music *m, int i) {
    return m->img[i] ? gdk_pixbuf_get_width(m->img[i]) : 7 * m->k;
}

static int layout(Music *m, int x0[E_COUNT], int x1[E_COUNT]) {
    int x = 0;
    const int widths[E_COUNT] = {m->seek_w, icon_w(m, I_PREV), icon_w(m, I_PLAY),
                                 icon_w(m, I_NEXT), icon_w(m, I_APP)};
    for (int e = 0; e < E_COUNT; e++) {
        if (!m->present && e != E_APP) {
            x0[e] = x1[e] = -1;
            continue;
        }
        x0[e] = x;
        x1[e] = x + widths[e];
        x = x1[e] + m->gap;
    }
    return x - m->gap;
}

static int element_at(Music *m, double px) {
    int x0[E_COUNT], x1[E_COUNT];
    layout(m, x0, x1);
    for (int e = 0; e < E_COUNT; e++)
        if (x0[e] >= 0 && px >= x0[e] && px < x1[e]) return e;
    return -1;
}

static void resize(Music *m) {
    int x0[E_COUNT], x1[E_COUNT];
    gtk_widget_set_size_request(m->area, layout(m, x0, x1), -1);
    gtk_widget_queue_draw(m->area);
}

static double seek_frac(Music *m) {
    if (m->dragging) return m->drag_frac;
    if (m->length <= 0) return 0;
    return CLAMP((double)m->position / m->length, 0, 1);
}

static int knob_center(Music *m, double frac) {
    int kw = icon_w(m, I_KNOB), room = m->seek_w - kw;
    int steps = room / m->k;
    return kw / 2 + (int)(frac * steps + 0.5) * m->k;
}

static double frac_at(Music *m, double px) {
    int x0[E_COUNT], x1[E_COUNT];
    layout(m, x0, x1);
    int kw = icon_w(m, I_KNOB);
    double room = m->seek_w - kw;
    return room > 0 ? CLAMP((px - x0[E_SEEK] - kw / 2.0) / room, 0, 1) : 0;
}

static void paint(cairo_t *cr, GdkPixbuf *p, int x, int y) {
    if (!p) return;
    gdk_cairo_set_source_pixbuf(cr, p, x, y);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
    cairo_paint(cr);
}

static void paint_icon(Music *m, cairo_t *cr, int i, int e, int x) {
    GdkPixbuf *p = (m->hover_el == e && m->hover[i]) ? m->hover[i] : m->img[i];
    if (!p) return;
    int y = m->top + (7 * m->k - gdk_pixbuf_get_height(p)) / 2;
    paint(cr, p, x, y);
}

static gboolean on_draw(GtkWidget *w, cairo_t *cr, gpointer data) {
    (void)w;
    Music *m = data;
    int x0[E_COUNT], x1[E_COUNT];
    layout(m, x0, x1);

    if (m->present) {
        int c = x0[E_SEEK] + knob_center(m, seek_frac(m));
        int y = m->top + m->line_y;
        gdk_cairo_set_source_rgba(cr, &m->played);
        cairo_rectangle(cr, x0[E_SEEK], y, c - x0[E_SEEK], m->line);
        cairo_fill(cr);
        gdk_cairo_set_source_rgba(cr, &m->rest);
        cairo_rectangle(cr, c, y, x1[E_SEEK] - c, m->line);
        cairo_fill(cr);
        GdkPixbuf *knob = (m->hover_el == E_SEEK || m->dragging) && m->hover[I_KNOB]
                              ? m->hover[I_KNOB] : m->img[I_KNOB];
        if (knob) {
            int kw = gdk_pixbuf_get_width(knob), kh = gdk_pixbuf_get_height(knob);
            paint(cr, knob, c - kw / 2, m->top + (7 * m->k - kh) / 2);
        }
        paint_icon(m, cr, I_PREV, E_PREV, x0[E_PREV]);
        paint_icon(m, cr, m->playing ? I_PAUSE : I_PLAY, E_PLAY, x0[E_PLAY]);
        paint_icon(m, cr, I_NEXT, E_NEXT, x0[E_NEXT]);
    }
    paint_icon(m, cr, I_APP, E_APP, x0[E_APP]);
    return FALSE;
}

static void call(Music *m, const char *iface, const char *method, GVariant *args) {
    if (!m->conn) return;
    g_dbus_connection_call(m->conn, m->bus, MPRIS_PATH, iface, method, args, NULL,
                           G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
}

static void apply_metadata(Music *m, GVariant *meta) {
    gint64 len = 0;
    GVariant *v;
    if ((v = g_variant_lookup_value(meta, "mpris:length", NULL))) {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_INT64)) len = g_variant_get_int64(v);
        else if (g_variant_is_of_type(v, G_VARIANT_TYPE_UINT64)) len = (gint64)g_variant_get_uint64(v);
        g_variant_unref(v);
    }
    m->length = len;
    g_clear_pointer(&m->title, g_free);
    char *title = NULL, *artist = NULL;
    if ((v = g_variant_lookup_value(meta, "xesam:title", G_VARIANT_TYPE_STRING))) {
        title = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    if ((v = g_variant_lookup_value(meta, "xesam:artist", NULL))) {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING_ARRAY)) {
            const char **names = g_variant_get_strv(v, NULL);
            artist = g_strjoinv(", ", (char **)names);
            g_free(names);
        } else if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING)) {
            artist = g_variant_dup_string(v, NULL);
        }
        g_variant_unref(v);
    }
    if (artist && *artist && title && *title) m->title = g_strdup_printf("%s - %s", artist, title);
    else if (title && *title) m->title = g_strdup(title);
    else if (artist && *artist) m->title = g_strdup(artist);
    g_free(title);
    g_free(artist);
    g_clear_pointer(&m->trackid, g_free);
    if ((v = g_variant_lookup_value(meta, "mpris:trackid", NULL))) {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_OBJECT_PATH) ||
            g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            m->trackid = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
}

static void update_label(Music *m) {
    if (!m->present || !m->title || !*m->title || m->title_len <= 0) {
        gtk_widget_hide(m->label);
        return;
    }
    char *text;
    if (g_utf8_strlen(m->title, -1) > m->title_len) {
        char *cut = g_utf8_substring(m->title, 0, m->title_len - 1);
        char *trimmed = g_strchomp(cut);
        text = g_strconcat(trimmed, "\u2026", NULL);
        g_free(cut);
    } else {
        text = g_strdup(m->title);
    }
    gtk_label_set_text(GTK_LABEL(m->label), text);
    gtk_widget_set_tooltip_text(m->label, m->title);
    gtk_widget_show(m->label);
    g_free(text);
}

static void apply_props(Music *m, GVariant *dict) {
    GVariant *v;
    if ((v = g_variant_lookup_value(dict, "PlaybackStatus", G_VARIANT_TYPE_STRING))) {
        m->playing = g_strcmp0(g_variant_get_string(v, NULL), "Playing") == 0;
        g_variant_unref(v);
    }
    if ((v = g_variant_lookup_value(dict, "Metadata", G_VARIANT_TYPE_VARDICT))) {
        apply_metadata(m, v);
        update_label(m);
        g_variant_unref(v);
    }
    if ((v = g_variant_lookup_value(dict, "Position", G_VARIANT_TYPE_INT64))) {
        m->position = g_variant_get_int64(v);
        g_variant_unref(v);
    }
    gtk_widget_queue_draw(m->area);
}

static void got_all(GObject *src, GAsyncResult *res, gpointer data) {
    GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, NULL);
    if (!r) return;
    GVariant *dict = g_variant_get_child_value(r, 0);
    apply_props(data, dict);
    g_variant_unref(dict);
    g_variant_unref(r);
}

static void got_position(GObject *src, GAsyncResult *res, gpointer data) {
    Music *m = data;
    GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, NULL);
    if (!r) return;
    GVariant *box, *v;
    g_variant_get(r, "(v)", &box);
    v = box;
    if (g_variant_is_of_type(v, G_VARIANT_TYPE_INT64)) {
        gint64 pos = g_variant_get_int64(v);
        if (pos != m->position) {
            m->position = pos;
            if (!m->dragging) gtk_widget_queue_draw(m->area);
        }
    }
    g_variant_unref(box);
    g_variant_unref(r);
}

static void fetch_all(Music *m) {
    g_dbus_connection_call(m->conn, m->bus, MPRIS_PATH, "org.freedesktop.DBus.Properties", "GetAll",
                           g_variant_new("(s)", PLAYER_IFACE), G_VARIANT_TYPE("(a{sv})"),
                           G_DBUS_CALL_FLAGS_NONE, -1, NULL, got_all, m);
}

static gboolean poll_position(gpointer data) {
    Music *m = data;
    if (m->present && m->playing)
        g_dbus_connection_call(m->conn, m->bus, MPRIS_PATH, "org.freedesktop.DBus.Properties", "Get",
                               g_variant_new("(ss)", PLAYER_IFACE, "Position"), G_VARIANT_TYPE("(v)"),
                               G_DBUS_CALL_FLAGS_NONE, -1, NULL, got_position, m);
    return G_SOURCE_CONTINUE;
}

static void on_props_changed(GDBusConnection *c, const char *sender, const char *path,
                             const char *iface, const char *signal, GVariant *params, gpointer data) {
    (void)c; (void)sender; (void)path; (void)iface; (void)signal;
    const char *which;
    GVariant *changed;
    g_variant_get(params, "(&s@a{sv}@as)", &which, &changed, NULL);
    if (g_strcmp0(which, PLAYER_IFACE) == 0) apply_props(data, changed);
    g_variant_unref(changed);
}

static void on_seeked(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                      const char *signal, GVariant *params, gpointer data) {
    (void)c; (void)sender; (void)path; (void)iface; (void)signal;
    Music *m = data;
    g_variant_get(params, "(x)", &m->position);
    gtk_widget_queue_draw(m->area);
}

static void on_appeared(GDBusConnection *c, const char *name, const char *owner, gpointer data) {
    (void)c; (void)name;
    Music *m = data;
    m->present = TRUE;
    m->sub_props = g_dbus_connection_signal_subscribe(
        m->conn, owner, "org.freedesktop.DBus.Properties", "PropertiesChanged", MPRIS_PATH, NULL,
        G_DBUS_SIGNAL_FLAGS_NONE, on_props_changed, m, NULL);
    m->sub_seeked = g_dbus_connection_signal_subscribe(m->conn, owner, PLAYER_IFACE, "Seeked", MPRIS_PATH,
                                                       NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_seeked, m, NULL);
    fetch_all(m);
    resize(m);
}

static void on_vanished(GDBusConnection *c, const char *name, gpointer data) {
    (void)c; (void)name;
    Music *m = data;
    m->present = m->playing = FALSE;
    m->length = m->position = 0;
    g_clear_pointer(&m->title, g_free);
    update_label(m);
    if (m->sub_props) g_dbus_connection_signal_unsubscribe(m->conn, m->sub_props);
    if (m->sub_seeked) g_dbus_connection_signal_unsubscribe(m->conn, m->sub_seeked);
    m->sub_props = m->sub_seeked = 0;
    resize(m);
}

static void seek_to(Music *m, double frac) {
    if (m->length <= 0) return;
    gint64 pos = (gint64)(frac * m->length);
    if (m->trackid && g_variant_is_object_path(m->trackid))
        call(m, PLAYER_IFACE, "SetPosition", g_variant_new("(ox)", m->trackid, pos));
    else
        call(m, PLAYER_IFACE, "Seek", g_variant_new("(x)", pos - m->position));
    m->position = pos;
}

static void open_app(Music *m) {
    if (m->present)
        call(m, MPRIS_IFACE, "Raise", NULL);
    else if (m->launch && *m->launch)
        g_spawn_command_line_async(m->launch, NULL);
}

static gboolean on_press(GtkWidget *w, GdkEventButton *ev, gpointer data) {
    (void)w;
    Music *m = data;
    if (ev->button != 1 || ev->type != GDK_BUTTON_PRESS) return FALSE;
    m->press_el = element_at(m, ev->x);
    if (m->press_el == E_SEEK) {
        m->dragging = TRUE;
        m->drag_frac = frac_at(m, ev->x);
        gtk_widget_queue_draw(m->area);
    }
    return TRUE;
}

static gboolean on_release(GtkWidget *w, GdkEventButton *ev, gpointer data) {
    (void)w;
    Music *m = data;
    if (ev->button != 1) return FALSE;
    if (m->dragging) {
        m->dragging = FALSE;
        seek_to(m, frac_at(m, ev->x));
    } else if (m->press_el >= 0 && m->press_el == element_at(m, ev->x)) {
        switch (m->press_el) {
            case E_PREV: call(m, PLAYER_IFACE, "Previous", NULL); break;
            case E_PLAY: call(m, PLAYER_IFACE, "PlayPause", NULL); break;
            case E_NEXT: call(m, PLAYER_IFACE, "Next", NULL); break;
            case E_APP: open_app(m); break;
        }
    }
    m->press_el = -1;
    gtk_widget_queue_draw(m->area);
    return TRUE;
}

static gboolean on_motion(GtkWidget *w, GdkEventMotion *ev, gpointer data) {
    (void)w;
    Music *m = data;
    if (m->dragging) {
        m->drag_frac = frac_at(m, ev->x);
        gtk_widget_queue_draw(m->area);
    }
    int el = element_at(m, ev->x);
    if (el != m->hover_el) {
        m->hover_el = el;
        gtk_widget_queue_draw(m->area);
    }
    return FALSE;
}

static gboolean on_leave(GtkWidget *w, GdkEventCrossing *ev, gpointer data) {
    (void)w; (void)ev;
    Music *m = data;
    m->hover_el = -1;
    gtk_widget_queue_draw(m->area);
    return FALSE;
}

void *wbcffi_init(const wbcffi_init_info *info, const wbcffi_config_entry *cfg, size_t n) {
    Music *m = g_new0(Music, 1);
    m->k = 1;
    m->seek_w = 40;
    m->gap = 2;
    m->line = 1;
    m->line_y = 3;
    m->title_len = 24;
    m->hover_el = m->press_el = -1;
    gdk_rgba_parse(&m->played, "#ffffff");
    gdk_rgba_parse(&m->rest, "#aaaaaa");
    char *icons = NULL, *app_icon = NULL, *player = NULL;

    for (size_t i = 0; i < n; i++) {
        const char *key = cfg[i].key;
        char *v = json_str(cfg[i].value);
        if (!strcmp(key, "scale")) m->k = MAX(1, atoi(v));
        else if (!strcmp(key, "seek-width")) m->seek_w = atoi(v);
        else if (!strcmp(key, "gap")) m->gap = atoi(v);
        else if (!strcmp(key, "title-length")) m->title_len = atoi(v);
        else if (!strcmp(key, "top")) m->top = atoi(v);
        else if (!strcmp(key, "line")) m->line = atoi(v);
        else if (!strcmp(key, "line-y")) m->line_y = atoi(v);
        else if (!strcmp(key, "played")) gdk_rgba_parse(&m->played, v);
        else if (!strcmp(key, "rest")) gdk_rgba_parse(&m->rest, v);
        else if (!strcmp(key, "player")) { player = v; continue; }
        else if (!strcmp(key, "launch")) { m->launch = v; continue; }
        else if (!strcmp(key, "icons")) { icons = v; continue; }
        else if (!strcmp(key, "app-icon")) { app_icon = v; continue; }
        g_free(v);
    }

    if (icons)
        for (int i = 0; i < I_COUNT; i++)
            if (icon_names[i]) {
                m->img[i] = load(icons, icon_names[i], "");
                m->hover[i] = load(icons, icon_names[i], "_hover");
            }
    if (app_icon) {
        m->img[I_APP] = gdk_pixbuf_new_from_file(app_icon, NULL);
        char *base = g_strndup(app_icon, strlen(app_icon) - (g_str_has_suffix(app_icon, ".png") ? 4 : 0));
        char *hover = g_strdup_printf("%s_hover.png", base);
        m->hover[I_APP] = gdk_pixbuf_new_from_file(hover, NULL);
        g_free(base);
        g_free(hover);
    }
    g_free(icons);
    g_free(app_icon);

    m->area = gtk_drawing_area_new();
    gtk_widget_add_events(m->area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                                       GDK_POINTER_MOTION_MASK | GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(m->area, "draw", G_CALLBACK(on_draw), m);
    g_signal_connect(m->area, "button-press-event", G_CALLBACK(on_press), m);
    g_signal_connect(m->area, "button-release-event", G_CALLBACK(on_release), m);
    g_signal_connect(m->area, "motion-notify-event", G_CALLBACK(on_motion), m);
    g_signal_connect(m->area, "leave-notify-event", G_CALLBACK(on_leave), m);
    m->label = gtk_label_new(NULL);
    gtk_widget_set_name(m->label, "music-title");
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, m->gap);
    gtk_widget_set_name(box, "music");
    gtk_box_pack_start(GTK_BOX(box), m->area, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), m->label, FALSE, FALSE, 0);
    gtk_container_add(info->get_root_widget(info->obj), box);
    resize(m);
    gtk_widget_show_all(box);
    gtk_widget_hide(m->label);

    m->conn = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    m->bus = g_strdup_printf("org.mpris.MediaPlayer2.%s", player ? player : "ytm_rs");
    g_free(player);
    if (m->conn) {
        m->watch = g_bus_watch_name_on_connection(m->conn, m->bus, G_BUS_NAME_WATCHER_FLAGS_NONE,
                                                  on_appeared, on_vanished, m, NULL);
        m->poll = g_timeout_add(POLL_MS, poll_position, m);
    }
    return m;
}

void wbcffi_deinit(void *instance) {
    Music *m = instance;
    if (m->poll) g_source_remove(m->poll);
    if (m->watch) g_bus_unwatch_name(m->watch);
    if (m->sub_props) g_dbus_connection_signal_unsubscribe(m->conn, m->sub_props);
    if (m->sub_seeked) g_dbus_connection_signal_unsubscribe(m->conn, m->sub_seeked);
    for (int i = 0; i < I_COUNT; i++) {
        g_clear_object(&m->img[i]);
        g_clear_object(&m->hover[i]);
    }
    g_clear_object(&m->conn);
    g_free(m->bus);
    g_free(m->launch);
    g_free(m->trackid);
    g_free(m->title);
    g_free(m);
}

void wbcffi_update(void *instance) { (void)instance; }
void wbcffi_refresh(void *instance, int signal) { (void)instance; (void)signal; }
void wbcffi_doaction(void *instance, const char *action) { (void)instance; (void)action; }
