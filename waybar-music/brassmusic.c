#include <gtk/gtk.h>
#include <stdlib.h>
#include <string.h>

#include "waybar_cffi_module.h"

const size_t wbcffi_version = 2;

#define MPRIS_PREFIX "org.mpris.MediaPlayer2."
#define MPRIS_PATH "/org/mpris/MediaPlayer2"
#define MPRIS_IFACE "org.mpris.MediaPlayer2"
#define PLAYER_IFACE "org.mpris.MediaPlayer2.Player"
#define PROPS_IFACE "org.freedesktop.DBus.Properties"
#define SNI_IFACE "org.kde.StatusNotifierItem"
#define MENU_IFACE "com.canonical.dbusmenu"
#define POLL_MS 500
#define SYNC_MS 500

enum { E_SEEK, E_PREV, E_PLAY, E_NEXT, E_APP, E_COUNT };
enum { I_PREV, I_PLAY, I_PAUSE, I_NEXT, I_KNOB, I_COUNT };
static const char *icon_names[I_COUNT] = {"prev", "play", "pause", "next", "knob"};

typedef struct {
    GdkPixbuf *img, *hover;
} Icon;

typedef struct {
    char *bus, *owner, *identity, *title, *trackid;
    gboolean playing, can_raise, can_seek;
    gint64 length, position, active;
} Player;

typedef struct {
    GtkWidget *area, *label;
    int k, seek_w, gap, top, line, line_y, title_len;
    GdkRGBA played, rest;
    Icon btn[I_COUNT], launch_icon, fallback_icon;
    GHashTable *app_icons;
    char *only, *launch;

    GDBusConnection *conn;
    guint sub_owner, sub_props, sub_seeked, poll;
    GPtrArray *players;
    Player *cur;

    int hover_el, press_el;
    gboolean dragging;
    double drag_frac;
} Music;

typedef struct {
    Music *m;
    char *bus;
} Req;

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

static Icon load_icon(const char *path) {
    Icon ic = {NULL, NULL};
    if (!path || !*path) return ic;
    ic.img = gdk_pixbuf_new_from_file(path, NULL);
    char *base = g_strndup(path, strlen(path) - (g_str_has_suffix(path, ".png") ? 4 : 0));
    char *hover = g_strdup_printf("%s_hover.png", base);
    ic.hover = gdk_pixbuf_new_from_file(hover, NULL);
    g_free(base);
    g_free(hover);
    return ic;
}

static void free_icon(Icon *ic) {
    g_clear_object(&ic->img);
    g_clear_object(&ic->hover);
}

static void free_icon_ptr(gpointer p) {
    free_icon(p);
    g_free(p);
}

static void free_player(gpointer data) {
    Player *p = data;
    g_free(p->bus);
    g_free(p->owner);
    g_free(p->identity);
    g_free(p->title);
    g_free(p->trackid);
    g_free(p);
}

static Player *by_bus(Music *m, const char *bus) {
    for (guint i = 0; i < m->players->len; i++) {
        Player *p = g_ptr_array_index(m->players, i);
        if (!g_strcmp0(p->bus, bus)) return p;
    }
    return NULL;
}

static Player *by_owner(Music *m, const char *owner) {
    for (guint i = 0; i < m->players->len; i++) {
        Player *p = g_ptr_array_index(m->players, i);
        if (!g_strcmp0(p->owner, owner)) return p;
    }
    return NULL;
}

static Icon *app_icon(Music *m) {
    if (!m->cur) return &m->launch_icon;
    Icon *ic = g_hash_table_lookup(m->app_icons, m->cur->bus + strlen(MPRIS_PREFIX));
    return ic && ic->img ? ic : &m->fallback_icon;
}

static int icon_w(Music *m, GdkPixbuf *p) {
    return p ? gdk_pixbuf_get_width(p) : 7 * m->k;
}

static gboolean seekable(Music *m) {
    return m->cur && m->cur->can_seek && m->cur->length > 0;
}

static int layout(Music *m, int x0[E_COUNT], int x1[E_COUNT]) {
    int x = 0;
    const int widths[E_COUNT] = {m->seek_w, icon_w(m, m->btn[I_PREV].img), icon_w(m, m->btn[I_PLAY].img),
                                 icon_w(m, m->btn[I_NEXT].img), icon_w(m, app_icon(m)->img)};
    for (int e = 0; e < E_COUNT; e++) {
        if (!m->cur && e != E_APP) {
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

static double seek_frac(Music *m) {
    if (m->dragging) return m->drag_frac;
    if (!seekable(m)) return 0;
    return CLAMP((double)m->cur->position / m->cur->length, 0, 1);
}

static int knob_center(Music *m, double frac) {
    int kw = icon_w(m, m->btn[I_KNOB].img), room = m->seek_w - kw;
    int steps = room / m->k;
    return kw / 2 + (int)(frac * steps + 0.5) * m->k;
}

static double frac_at(Music *m, double px) {
    int x0[E_COUNT], x1[E_COUNT];
    layout(m, x0, x1);
    int kw = icon_w(m, m->btn[I_KNOB].img);
    double room = m->seek_w - kw;
    return room > 0 ? CLAMP((px - x0[E_SEEK] - kw / 2.0) / room, 0, 1) : 0;
}

static void paint(cairo_t *cr, GdkPixbuf *p, int x, int y) {
    if (!p) return;
    gdk_cairo_set_source_pixbuf(cr, p, x, y);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
    cairo_paint(cr);
}

static void paint_icon(Music *m, cairo_t *cr, Icon *ic, int e, int x) {
    GdkPixbuf *p = (m->hover_el == e && ic->hover) ? ic->hover : ic->img;
    if (!p) return;
    paint(cr, p, x, m->top + (7 * m->k - gdk_pixbuf_get_height(p)) / 2);
}

static gboolean on_draw(GtkWidget *w, cairo_t *cr, gpointer data) {
    (void)w;
    Music *m = data;
    int x0[E_COUNT], x1[E_COUNT];
    layout(m, x0, x1);

    if (m->cur) {
        int y = m->top + m->line_y;
        if (seekable(m) || m->dragging) {
            int c = x0[E_SEEK] + knob_center(m, seek_frac(m));
            gdk_cairo_set_source_rgba(cr, &m->played);
            cairo_rectangle(cr, x0[E_SEEK], y, c - x0[E_SEEK], m->line);
            cairo_fill(cr);
            gdk_cairo_set_source_rgba(cr, &m->rest);
            cairo_rectangle(cr, c, y, x1[E_SEEK] - c, m->line);
            cairo_fill(cr);
            Icon *k = &m->btn[I_KNOB];
            GdkPixbuf *knob = (m->hover_el == E_SEEK || m->dragging) && k->hover ? k->hover : k->img;
            if (knob) {
                int kw = gdk_pixbuf_get_width(knob), kh = gdk_pixbuf_get_height(knob);
                paint(cr, knob, c - kw / 2, m->top + (7 * m->k - kh) / 2);
            }
        } else {
            gdk_cairo_set_source_rgba(cr, &m->rest);
            cairo_rectangle(cr, x0[E_SEEK], y, x1[E_SEEK] - x0[E_SEEK], m->line);
            cairo_fill(cr);
        }
        paint_icon(m, cr, &m->btn[I_PREV], E_PREV, x0[E_PREV]);
        paint_icon(m, cr, &m->btn[m->cur->playing ? I_PAUSE : I_PLAY], E_PLAY, x0[E_PLAY]);
        paint_icon(m, cr, &m->btn[I_NEXT], E_NEXT, x0[E_NEXT]);
    }
    paint_icon(m, cr, app_icon(m), E_APP, x0[E_APP]);
    return FALSE;
}

static void update_label(Music *m) {
    const char *t = m->cur ? m->cur->title : NULL;
    if (!t || !*t || m->title_len <= 0) {
        gtk_widget_hide(m->label);
        return;
    }
    char *text;
    if (g_utf8_strlen(t, -1) > m->title_len) {
        char *cut = g_utf8_substring(t, 0, m->title_len - 1);
        text = g_strconcat(g_strchomp(cut), "…", NULL);
        g_free(cut);
    } else {
        text = g_strdup(t);
    }
    gtk_label_set_text(GTK_LABEL(m->label), text);
    gtk_widget_set_tooltip_text(m->label, t);
    gtk_widget_show(m->label);
    g_free(text);
}

static void refresh(Music *m) {
    int x0[E_COUNT], x1[E_COUNT];
    gtk_widget_set_size_request(m->area, layout(m, x0, x1), -1);
    update_label(m);
    gtk_widget_queue_draw(m->area);
}

static void choose(Music *m) {
    Player *best = NULL;
    for (guint i = 0; i < m->players->len; i++) {
        Player *p = g_ptr_array_index(m->players, i);
        if (m->only && g_strcmp0(p->bus, m->only)) continue;
        if (!best || (p->playing && !best->playing) ||
            (p->playing == best->playing && p->active > best->active))
            best = p;
    }
    if (best != m->cur) {
        m->cur = best;
        m->dragging = FALSE;
    }
    refresh(m);
}

static void call(Music *m, const char *iface, const char *method, GVariant *args) {
    if (!m->conn || !m->cur) return;
    g_dbus_connection_call(m->conn, m->cur->bus, MPRIS_PATH, iface, method, args, NULL,
                           G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
}

static void apply_metadata(Player *p, GVariant *meta) {
    gint64 len = 0;
    GVariant *v;
    if ((v = g_variant_lookup_value(meta, "mpris:length", NULL))) {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_INT64)) len = g_variant_get_int64(v);
        else if (g_variant_is_of_type(v, G_VARIANT_TYPE_UINT64)) len = (gint64)g_variant_get_uint64(v);
        g_variant_unref(v);
    }
    p->length = len;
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
    g_free(p->title);
    if (artist && *artist && title && *title) p->title = g_strdup_printf("%s - %s", artist, title);
    else if (title && *title) p->title = g_strdup(title);
    else if (artist && *artist) p->title = g_strdup(artist);
    else p->title = NULL;
    g_free(title);
    g_free(artist);
    g_clear_pointer(&p->trackid, g_free);
    if ((v = g_variant_lookup_value(meta, "mpris:trackid", NULL))) {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_OBJECT_PATH) || g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            p->trackid = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
}

static void apply_props(Music *m, Player *p, GVariant *dict) {
    GVariant *v;
    gboolean was_playing = p->playing;
    if ((v = g_variant_lookup_value(dict, "PlaybackStatus", G_VARIANT_TYPE_STRING))) {
        p->playing = !g_strcmp0(g_variant_get_string(v, NULL), "Playing");
        g_variant_unref(v);
    }
    if ((v = g_variant_lookup_value(dict, "Metadata", G_VARIANT_TYPE_VARDICT))) {
        apply_metadata(p, v);
        g_variant_unref(v);
    }
    if ((v = g_variant_lookup_value(dict, "Position", G_VARIANT_TYPE_INT64))) {
        p->position = g_variant_get_int64(v);
        g_variant_unref(v);
    }
    if ((v = g_variant_lookup_value(dict, "CanSeek", G_VARIANT_TYPE_BOOLEAN))) {
        p->can_seek = g_variant_get_boolean(v);
        g_variant_unref(v);
    }
    if ((v = g_variant_lookup_value(dict, "CanRaise", G_VARIANT_TYPE_BOOLEAN))) {
        p->can_raise = g_variant_get_boolean(v);
        g_variant_unref(v);
    }
    if ((v = g_variant_lookup_value(dict, "Identity", G_VARIANT_TYPE_STRING))) {
        g_free(p->identity);
        p->identity = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    if (p->playing && !was_playing) p->active = g_get_monotonic_time();
    choose(m);
}

static Req *req_new(Music *m, const char *bus) {
    Req *r = g_new(Req, 1);
    r->m = m;
    r->bus = g_strdup(bus);
    return r;
}

static void req_free(Req *r) {
    g_free(r->bus);
    g_free(r);
}

static void got_all(GObject *src, GAsyncResult *res, gpointer data) {
    Req *rq = data;
    GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, NULL);
    Player *p = by_bus(rq->m, rq->bus);
    if (r && p) {
        GVariant *dict = g_variant_get_child_value(r, 0);
        apply_props(rq->m, p, dict);
        g_variant_unref(dict);
    }
    if (r) g_variant_unref(r);
    req_free(rq);
}

static void got_position(GObject *src, GAsyncResult *res, gpointer data) {
    Req *rq = data;
    Music *m = rq->m;
    GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, NULL);
    Player *p = by_bus(m, rq->bus);
    if (r && p) {
        GVariant *v;
        g_variant_get(r, "(v)", &v);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_INT64)) {
            gint64 pos = g_variant_get_int64(v);
            if (pos != p->position) {
                p->position = pos;
                if (p == m->cur && !m->dragging) gtk_widget_queue_draw(m->area);
            }
        }
        g_variant_unref(v);
    }
    if (r) g_variant_unref(r);
    req_free(rq);
}

static void got_metadata(GObject *src, GAsyncResult *res, gpointer data) {
    Req *rq = data;
    GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, NULL);
    Player *p = by_bus(rq->m, rq->bus);
    if (r && p) {
        GVariant *v;
        g_variant_get(r, "(v)", &v);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_VARDICT)) {
            apply_metadata(p, v);
            choose(rq->m);
        }
        g_variant_unref(v);
    }
    if (r) g_variant_unref(r);
    req_free(rq);
}

static void fetch(Music *m, const char *bus, const char *iface) {
    g_dbus_connection_call(m->conn, bus, MPRIS_PATH, PROPS_IFACE, "GetAll", g_variant_new("(s)", iface),
                           G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, -1, NULL, got_all,
                           req_new(m, bus));
}

static gboolean is_player(const char *name) {
    return g_str_has_prefix(name, MPRIS_PREFIX) && strcmp(name, MPRIS_PREFIX "playerctld");
}

static void add_player(Music *m, const char *bus, const char *owner) {
    if (by_bus(m, bus)) return;
    Player *p = g_new0(Player, 1);
    p->bus = g_strdup(bus);
    p->owner = g_strdup(owner);
    p->active = g_get_monotonic_time();
    g_ptr_array_add(m->players, p);
    fetch(m, bus, MPRIS_IFACE);
    fetch(m, bus, PLAYER_IFACE);
    g_dbus_connection_call(m->conn, bus, MPRIS_PATH, PROPS_IFACE, "Get",
                           g_variant_new("(ss)", PLAYER_IFACE, "Metadata"), G_VARIANT_TYPE("(v)"),
                           G_DBUS_CALL_FLAGS_NONE, -1, NULL, got_metadata, req_new(m, bus));
    choose(m);
}

static void remove_player(Music *m, const char *bus) {
    Player *p = by_bus(m, bus);
    if (!p) return;
    if (m->cur == p) m->cur = NULL;
    g_ptr_array_remove(m->players, p);
    choose(m);
}

static gboolean poll_position(gpointer data) {
    Music *m = data;
    if (m->cur && m->cur->playing)
        g_dbus_connection_call(m->conn, m->cur->bus, MPRIS_PATH, PROPS_IFACE, "Get",
                               g_variant_new("(ss)", PLAYER_IFACE, "Position"), G_VARIANT_TYPE("(v)"),
                               G_DBUS_CALL_FLAGS_NONE, -1, NULL, got_position, req_new(m, m->cur->bus));
    return G_SOURCE_CONTINUE;
}

static void on_owner_changed(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                             const char *signal, GVariant *params, gpointer data) {
    (void)c; (void)sender; (void)path; (void)iface; (void)signal;
    const char *name, *old_owner, *new_owner;
    g_variant_get(params, "(&s&s&s)", &name, &old_owner, &new_owner);
    if (!is_player(name)) return;
    if (*old_owner) remove_player(data, name);
    if (*new_owner) add_player(data, name, new_owner);
}

static void on_props_changed(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                             const char *signal, GVariant *params, gpointer data) {
    (void)c; (void)path; (void)iface; (void)signal;
    Player *p = by_owner(data, sender);
    if (!p) return;
    const char *which;
    GVariant *changed;
    g_variant_get(params, "(&s@a{sv}@as)", &which, &changed, NULL);
    if (!strcmp(which, PLAYER_IFACE) || !strcmp(which, MPRIS_IFACE)) apply_props(data, p, changed);
    g_variant_unref(changed);
}

static void on_seeked(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                      const char *signal, GVariant *params, gpointer data) {
    (void)c; (void)path; (void)iface; (void)signal;
    Music *m = data;
    Player *p = by_owner(m, sender);
    if (!p) return;
    g_variant_get(params, "(x)", &p->position);
    if (p == m->cur) gtk_widget_queue_draw(m->area);
}

static void list_players(Music *m) {
    GVariant *r = g_dbus_connection_call_sync(m->conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                              "org.freedesktop.DBus", "ListNames", NULL, G_VARIANT_TYPE("(as)"),
                                              G_DBUS_CALL_FLAGS_NONE, SYNC_MS, NULL, NULL);
    if (!r) return;
    GVariantIter *it;
    const char *name;
    g_variant_get(r, "(as)", &it);
    while (g_variant_iter_loop(it, "&s", &name)) {
        if (!is_player(name)) continue;
        GVariant *o = g_dbus_connection_call_sync(m->conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                  "org.freedesktop.DBus", "GetNameOwner", g_variant_new("(s)", name),
                                                  G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NONE, SYNC_MS, NULL, NULL);
        if (o) {
            const char *owner;
            g_variant_get(o, "(&s)", &owner);
            add_player(m, name, owner);
            g_variant_unref(o);
        }
    }
    g_variant_iter_free(it);
    g_variant_unref(r);
}

static void seek_to(Music *m, double frac) {
    if (!seekable(m)) return;
    Player *p = m->cur;
    gint64 pos = (gint64)(frac * p->length);
    if (p->trackid && g_variant_is_object_path(p->trackid))
        call(m, PLAYER_IFACE, "SetPosition", g_variant_new("(ox)", p->trackid, pos));
    else
        call(m, PLAYER_IFACE, "Seek", g_variant_new("(x)", pos - p->position));
    p->position = pos;
}

static GVariant *get_prop(Music *m, const char *bus, const char *path, const char *iface, const char *prop) {
    GVariant *r = g_dbus_connection_call_sync(m->conn, bus, path, PROPS_IFACE, "Get",
                                              g_variant_new("(ss)", iface, prop), G_VARIANT_TYPE("(v)"),
                                              G_DBUS_CALL_FLAGS_NONE, SYNC_MS, NULL, NULL);
    if (!r) return NULL;
    GVariant *v;
    g_variant_get(r, "(v)", &v);
    g_variant_unref(r);
    return v;
}

static guint32 pid_of(Music *m, const char *bus) {
    GVariant *r = g_dbus_connection_call_sync(m->conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                              "org.freedesktop.DBus", "GetConnectionUnixProcessID",
                                              g_variant_new("(s)", bus), G_VARIANT_TYPE("(u)"),
                                              G_DBUS_CALL_FLAGS_NONE, SYNC_MS, NULL, NULL);
    guint32 pid = 0;
    if (r) {
        g_variant_get(r, "(u)", &pid);
        g_variant_unref(r);
    }
    return pid;
}

static int menu_score(const char *label, const char *identity) {
    static const char *words[] = {"open", "show", "restore", "apri", "mostra", NULL};
    char *l = g_utf8_strdown(label, -1), *id = identity ? g_utf8_strdown(identity, -1) : NULL;
    GString *clean = g_string_new(NULL);
    for (const char *s = l; *s; s++)
        if (*s != '_') g_string_append_c(clean, *s);
    int score = 0;
    for (int i = 0; words[i]; i++)
        if (g_str_has_prefix(clean->str, words[i])) score = 2;
    if (score && id && *id && strstr(clean->str, id)) score++;
    g_string_free(clean, TRUE);
    g_free(l);
    g_free(id);
    return score;
}

static void find_menu_item(GVariant *node, const char *identity, int *best_id, int *best_score) {
    gint32 id;
    GVariant *props, *children;
    g_variant_get(node, "(i@a{sv}@av)", &id, &props, &children);
    const char *label = NULL, *type = NULL;
    gboolean enabled = TRUE, visible = TRUE;
    g_variant_lookup(props, "label", "&s", &label);
    g_variant_lookup(props, "type", "&s", &type);
    g_variant_lookup(props, "enabled", "b", &enabled);
    g_variant_lookup(props, "visible", "b", &visible);
    if (label && enabled && visible && g_strcmp0(type, "separator")) {
        int s = menu_score(label, identity);
        if (s > *best_score) {
            *best_score = s;
            *best_id = id;
        }
    }
    GVariantIter it;
    GVariant *child;
    g_variant_iter_init(&it, children);
    while ((child = g_variant_iter_next_value(&it))) {
        GVariant *inner = g_variant_get_variant(child);
        find_menu_item(inner, identity, best_id, best_score);
        g_variant_unref(inner);
        g_variant_unref(child);
    }
    g_variant_unref(props);
    g_variant_unref(children);
}

static gboolean open_from_menu(Music *m, const char *svc, const char *path, const char *identity) {
    GVariant *menu = get_prop(m, svc, path, SNI_IFACE, "Menu");
    if (!menu) return FALSE;
    const char *menu_path = g_variant_get_string(menu, NULL);
    GVariant *r = g_dbus_connection_call_sync(m->conn, svc, menu_path, MENU_IFACE, "GetLayout",
                                              g_variant_new("(ii@as)", 0, -1, g_variant_new_strv(NULL, 0)),
                                              G_VARIANT_TYPE("(u(ia{sv}av))"), G_DBUS_CALL_FLAGS_NONE, SYNC_MS,
                                              NULL, NULL);
    gboolean done = FALSE;
    if (r) {
        GVariant *root = g_variant_get_child_value(r, 1);
        int id = -1, score = 0;
        find_menu_item(root, identity, &id, &score);
        if (score >= 2) {
            g_dbus_connection_call(m->conn, svc, menu_path, MENU_IFACE, "Event",
                                   g_variant_new("(isvu)", id, "clicked", g_variant_new_int32(0), 0u), NULL,
                                   G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
            done = TRUE;
        }
        g_variant_unref(root);
        g_variant_unref(r);
    }
    g_variant_unref(menu);
    return done;
}

static gboolean open_from_tray(Music *m, Player *p, guint32 pid) {
    GVariant *items = get_prop(m, "org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
                               "org.kde.StatusNotifierWatcher", "RegisteredStatusNotifierItems");
    if (!items) return FALSE;
    gboolean done = FALSE;
    GVariantIter it;
    const char *item;
    g_variant_iter_init(&it, items);
    while (!done && g_variant_iter_next(&it, "&s", &item)) {
        const char *slash = strchr(item, '/');
        char *svc = slash ? g_strndup(item, slash - item) : g_strdup(item);
        const char *path = slash ? slash : "/StatusNotifierItem";
        if (pid_of(m, svc) == pid) {
            GVariant *is_menu = get_prop(m, svc, path, SNI_IFACE, "ItemIsMenu");
            gboolean menu = is_menu && g_variant_get_boolean(is_menu);
            if (is_menu) g_variant_unref(is_menu);
            if (menu) {
                done = open_from_menu(m, svc, path, p->identity);
            } else {
                g_dbus_connection_call(m->conn, svc, path, SNI_IFACE, "Activate", g_variant_new("(ii)", 0, 0),
                                       NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
                done = TRUE;
            }
        }
        g_free(svc);
    }
    g_variant_unref(items);
    return done;
}

static void open_app(Music *m) {
    Player *p = m->cur;
    if (!p) {
        if (m->launch && *m->launch) g_spawn_command_line_async(m->launch, NULL);
        return;
    }
    if (p->can_raise) {
        call(m, MPRIS_IFACE, "Raise", NULL);
        return;
    }
    guint32 pid = pid_of(m, p->bus);
    if (!pid || open_from_tray(m, p, pid)) return;
    char *cmd = g_strdup_printf("hyprctl dispatch focuswindow pid:%u", pid);
    g_spawn_command_line_async(cmd, NULL);
    g_free(cmd);
}

static gboolean on_press(GtkWidget *w, GdkEventButton *ev, gpointer data) {
    (void)w;
    Music *m = data;
    if (ev->button != 1 || ev->type != GDK_BUTTON_PRESS) return FALSE;
    m->press_el = element_at(m, ev->x);
    if (m->press_el == E_SEEK && seekable(m)) {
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
    m->app_icons = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, free_icon_ptr);
    m->players = g_ptr_array_new_with_free_func(free_player);
    char *icons = NULL;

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
        else if (!strcmp(key, "launch")) { m->launch = v; continue; }
        else if (!strcmp(key, "icons")) { icons = v; continue; }
        else if (!strcmp(key, "launch-icon")) m->launch_icon = load_icon(v);
        else if (!strcmp(key, "fallback-icon")) m->fallback_icon = load_icon(v);
        else if (!strcmp(key, "player") && strcmp(v, "auto")) m->only = g_strconcat(MPRIS_PREFIX, v, NULL);
        else if (g_str_has_prefix(key, "app-icon:")) {
            Icon *ic = g_new(Icon, 1);
            *ic = load_icon(v);
            g_hash_table_replace(m->app_icons, g_strdup(key + strlen("app-icon:")), ic);
        }
        g_free(v);
    }

    if (icons)
        for (int i = 0; i < I_COUNT; i++) {
            char *path = g_strdup_printf("%s/%s.png", icons, icon_names[i]);
            m->btn[i] = load_icon(path);
            g_free(path);
        }
    g_free(icons);

    m->area = gtk_drawing_area_new();
    gtk_widget_add_events(m->area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK |
                                       GDK_LEAVE_NOTIFY_MASK);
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
    gtk_widget_show_all(box);
    refresh(m);

    m->conn = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (m->conn) {
        m->sub_owner = g_dbus_connection_signal_subscribe(
            m->conn, "org.freedesktop.DBus", "org.freedesktop.DBus", "NameOwnerChanged", "/org/freedesktop/DBus",
            "org.mpris.MediaPlayer2", G_DBUS_SIGNAL_FLAGS_MATCH_ARG0_NAMESPACE, on_owner_changed, m, NULL);
        m->sub_props = g_dbus_connection_signal_subscribe(m->conn, NULL, PROPS_IFACE, "PropertiesChanged",
                                                          MPRIS_PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE,
                                                          on_props_changed, m, NULL);
        m->sub_seeked = g_dbus_connection_signal_subscribe(m->conn, NULL, PLAYER_IFACE, "Seeked", MPRIS_PATH, NULL,
                                                           G_DBUS_SIGNAL_FLAGS_NONE, on_seeked, m, NULL);
        list_players(m);
        m->poll = g_timeout_add(POLL_MS, poll_position, m);
    }
    return m;
}

void wbcffi_deinit(void *instance) {
    Music *m = instance;
    if (m->poll) g_source_remove(m->poll);
    if (m->conn) {
        g_dbus_connection_signal_unsubscribe(m->conn, m->sub_owner);
        g_dbus_connection_signal_unsubscribe(m->conn, m->sub_props);
        g_dbus_connection_signal_unsubscribe(m->conn, m->sub_seeked);
    }
    for (int i = 0; i < I_COUNT; i++) free_icon(&m->btn[i]);
    free_icon(&m->launch_icon);
    free_icon(&m->fallback_icon);
    g_hash_table_destroy(m->app_icons);
    g_ptr_array_free(m->players, TRUE);
    g_clear_object(&m->conn);
    g_free(m->only);
    g_free(m->launch);
    g_free(m);
}

void wbcffi_update(void *instance) { (void)instance; }
void wbcffi_refresh(void *instance, int signal) { (void)instance; (void)signal; }
void wbcffi_doaction(void *instance, const char *action) { (void)instance; (void)action; }
