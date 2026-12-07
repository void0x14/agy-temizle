#define _GNU_SOURCE
#include "agy.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    GtkWidget *win;
    GtkWidget *stack;
    GtkWidget *btn_tab_clean;
    GtkWidget *btn_tab_stats;

    /* Active sessions */
    GtkWidget *active_heading;
    GtkWidget *active_list;
    GtkWidget *btn_clean_active;

    /* Manual target */
    GtkWidget *entry_query;
    GtkWidget *lbl_match;
    GtkWidget *btn_clean_manual;

    /* Status bar */
    GtkWidget *lbl_status;

    /* Stats */
    GtkWidget *kpi_calls;
    GtkWidget *kpi_tokens;
    GtkWidget *kpi_runs;
    GtkWidget *stats_list;

    Session active[MAX_SESSIONS];
    size_t n_active;
    char selected_id[UUID_LEN + 1];

    Session manual;
    bool has_manual;
} App;

static const char *APP_CSS =
    "window { background: #0c0d10; color: #eef0f4; font-family: 'Inter', 'Cantarell', 'Noto Sans', sans-serif; font-size: 13px; }"
    ".topbar { padding: 14px 18px 10px 18px; border-bottom: 1px solid #1e2129; }"
    ".brand { font-size: 15px; font-weight: 700; letter-spacing: -0.3px; color: #f4f5f7; }"
    ".sub { font-size: 11px; color: #7e8594; }"
    ".seg { background: #14161b; border: 1px solid #232730; border-radius: 8px; padding: 2px; }"
    ".seg button { background: transparent; border: none; color: #8c93a3; padding: 5px 12px; border-radius: 6px; font-weight: 600; font-size: 12px; transition: all 120ms ease; }"
    ".seg button:hover { color: #e2e5ec; }"
    ".seg button.active { background: #232732; color: #f5f6f8; }"
    ".body { padding: 16px 18px; }"
    ".section-lbl { font-size: 11px; font-weight: 700; letter-spacing: 0.5px; color: #7e8594; margin-bottom: 6px; }"
    ".card { background: #13151a; border: 1px solid #222630; border-radius: 10px; padding: 12px; }"
    "list.slist { background: transparent; }"
    "list.slist row { background: #171a21; border: 1px solid #242833; border-radius: 8px; margin-bottom: 6px; padding: 9px 11px; transition: all 120ms ease; }"
    "list.slist row:hover { background: #1d212a; border-color: #323846; }"
    "list.slist row:selected { background: #211d15; border-color: #e5a93b; }"
    ".stitle { font-weight: 600; color: #eef0f4; font-size: 13px; }"
    ".badge { font-family: 'JetBrains Mono', monospace; font-size: 11px; font-weight: 600; padding: 2px 7px; border-radius: 5px; background: #262015; color: #e5a93b; }"
    ".badge-zero { background: #14221a; color: #4ade80; }"
    ".btn-primary { background: #e5a93b; color: #0c0d10; border: none; border-radius: 8px; padding: 9px 14px; font-weight: 700; font-size: 13px; transition: all 120ms ease; }"
    ".btn-primary:hover { background: #f0b94f; }"
    ".btn-primary:active { background: #cf952c; }"
    ".btn-primary:disabled { background: #23262f; color: #5b6170; }"
    ".btn-ghost { background: #181b22; color: #d5d9e2; border: 1px solid #282d38; border-radius: 8px; padding: 8px 12px; font-weight: 600; font-size: 12px; transition: all 120ms ease; }"
    ".btn-ghost:hover { background: #21252f; border-color: #383f4e; }"
    "entry { background: #101216; color: #eef0f4; border: 1px solid #262a34; border-radius: 8px; padding: 8px 10px; caret-color: #e5a93b; }"
    "entry:focus-within { border-color: #e5a93b; }"
    ".match-ok { font-size: 12px; color: #d2d6e0; margin-top: 6px; }"
    ".match-err { font-size: 12px; color: #858c99; margin-top: 6px; }"
    ".status { padding: 10px 18px; border-top: 1px solid #1e2129; background: #101216; font-size: 12px; color: #aeb4c2; }"
    ".status-ok { color: #4ade80; }"
    ".status-warn { color: #e5a93b; }"
    ".kpi-val { font-family: 'JetBrains Mono', monospace; font-size: 20px; font-weight: 700; color: #f4f5f7; }"
    ".kpi-lbl { font-size: 11px; color: #7e8594; margin-top: 2px; }"
    ".stat-meta { font-family: 'JetBrains Mono', monospace; font-size: 11px; color: #8c93a3; }";

static void set_status(App *a, const char *text, const char *cls) {
    gtk_label_set_text(GTK_LABEL(a->lbl_status), text);
    gtk_widget_remove_css_class(a->lbl_status, "status-ok");
    gtk_widget_remove_css_class(a->lbl_status, "status-warn");
    if (cls) gtk_widget_add_css_class(a->lbl_status, cls);
}

static void fmt_tokens(uint64_t tok, char *buf, size_t cap) {
    if (tok >= 1000000) snprintf(buf, cap, "%.2fM", (double)tok / 1e6);
    else if (tok >= 1000) snprintf(buf, cap, "%.1fk", (double)tok / 1e3);
    else snprintf(buf, cap, "%llu", (unsigned long long)tok);
}

static void refresh_stats(App *a) {
    GtkWidget *ch;
    while ((ch = gtk_widget_get_first_child(a->stats_list)) != NULL)
        gtk_list_box_remove(GTK_LIST_BOX(a->stats_list), ch);

    StatEntry *arr = NULL;
    uint64_t tot_calls = 0, tot_tokens = 0;
    size_t n = agy_load_stats(&arr, &tot_calls, &tot_tokens);

    char b1[32], b2[32], b3[32];
    snprintf(b1, sizeof(b1), "%llu", (unsigned long long)tot_calls);
    fmt_tokens(tot_tokens, b2, sizeof(b2));
    snprintf(b3, sizeof(b3), "%zu", n);
    gtk_label_set_text(GTK_LABEL(a->kpi_calls), b1);
    gtk_label_set_text(GTK_LABEL(a->kpi_tokens), b2);
    gtk_label_set_text(GTK_LABEL(a->kpi_runs), b3);

    if (n == 0) {
        GtkWidget *empty = gtk_label_new("Henüz temizlik kaydı yok.");
        gtk_widget_add_css_class(empty, "sub");
        gtk_widget_set_margin_top(empty, 14);
        gtk_list_box_append(GTK_LIST_BOX(a->stats_list), empty);
        free(arr);
        return;
    }

    for (size_t i = n; i > 0; i--) {
        StatEntry *e = &arr[i - 1];
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
        GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

        GtkWidget *ttl = gtk_label_new(e->title);
        gtk_label_set_xalign(GTK_LABEL(ttl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(ttl), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(ttl, TRUE);
        gtk_widget_add_css_class(ttl, "stitle");

        char tb[32], bdg[64];
        fmt_tokens(e->freed_tokens, tb, sizeof(tb));
        snprintf(bdg, sizeof(bdg), "%u tool · %s", e->cleared, tb);
        GtkWidget *badge = gtk_label_new(bdg);
        gtk_widget_add_css_class(badge, "badge");

        gtk_box_append(GTK_BOX(top), ttl);
        gtk_box_append(GTK_BOX(top), badge);

        struct tm tm_v;
        time_t tt = (time_t)e->ts;
        localtime_r(&tt, &tm_v);
        char dt[64];
        strftime(dt, sizeof(dt), "%d.%m.%Y %H:%M", &tm_v);
        GtkWidget *meta = gtk_label_new(dt);
        gtk_label_set_xalign(GTK_LABEL(meta), 0.0f);
        gtk_widget_add_css_class(meta, "stat-meta");

        gtk_box_append(GTK_BOX(box), top);
        gtk_box_append(GTK_BOX(box), meta);
        gtk_list_box_append(GTK_LIST_BOX(a->stats_list), box);
    }
    free(arr);
}

static void refresh_active(App *a) {
    a->n_active = agy_find_active(a->active, MAX_SESSIONS);

    GtkWidget *ch;
    while ((ch = gtk_widget_get_first_child(a->active_list)) != NULL)
        gtk_list_box_remove(GTK_LIST_BOX(a->active_list), ch);

    if (a->n_active == 0) {
        gtk_label_set_text(GTK_LABEL(a->active_heading), "AÇIK TERMİNAL OTURUMU");
        GtkWidget *lbl = gtk_label_new("Açık agy oturumu yok. Aşağıdan isim, UUID veya görsel ver.");
        gtk_widget_add_css_class(lbl, "sub");
        gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
        gtk_list_box_append(GTK_LIST_BOX(a->active_list), lbl);
        gtk_widget_set_sensitive(a->btn_clean_active, FALSE);
        a->selected_id[0] = '\0';
        return;
    }

    if (a->n_active == 1)
        gtk_label_set_text(GTK_LABEL(a->active_heading), "AÇIK TERMİNAL OTURUMU (VARSAYILAN)");
    else
        gtk_label_set_text(GTK_LABEL(a->active_heading), "BİRDEN FAZLA OTURUM AÇIK — HANGİSİ?");

    int sel_idx = 0;
    for (size_t i = 0; i < a->n_active; i++) {
        if (a->selected_id[0] && strcmp(a->active[i].id, a->selected_id) == 0) sel_idx = (int)i;
        GtkWidget *row_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *ttl = gtk_label_new(a->active[i].title);
        gtk_label_set_xalign(GTK_LABEL(ttl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(ttl), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(ttl, TRUE);
        gtk_widget_add_css_class(ttl, "stitle");

        char btxt[32];
        snprintf(btxt, sizeof(btxt), "%u tool", a->active[i].pending);
        GtkWidget *bdg = gtk_label_new(btxt);
        gtk_widget_add_css_class(bdg, "badge");
        if (a->active[i].pending == 0) gtk_widget_add_css_class(bdg, "badge-zero");

        gtk_box_append(GTK_BOX(row_box), ttl);
        gtk_box_append(GTK_BOX(row_box), bdg);
        gtk_list_box_append(GTK_LIST_BOX(a->active_list), row_box);
    }

    GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(a->active_list), sel_idx);
    if (r) gtk_list_box_select_row(GTK_LIST_BOX(a->active_list), r);
    snprintf(a->selected_id, sizeof(a->selected_id), "%s", a->active[sel_idx].id);
    gtk_widget_set_sensitive(a->btn_clean_active, TRUE);
}

static void run_clean_id(App *a, const char *uuid) {
    CleanResult r = agy_clean_session(uuid);
    if (r.err == 0) set_status(a, r.msg, r.was_open ? "status-warn" : "status-ok");
    else if (r.err == 3) set_status(a, r.msg, "status-ok");
    else set_status(a, r.msg, "status-warn");
    refresh_active(a);
    refresh_stats(a);
}

static void on_active_selected(GtkListBox *box, GtkListBoxRow *row, gpointer ud) {
    (void)box;
    App *a = ud;
    if (!row) return;
    int idx = gtk_list_box_row_get_index(row);
    if (idx >= 0 && (size_t)idx < a->n_active)
        snprintf(a->selected_id, sizeof(a->selected_id), "%s", a->active[idx].id);
}

static void on_active_activated(GtkListBox *box, GtkListBoxRow *row, gpointer ud) {
    (void)box;
    App *a = ud;
    if (!row) return;
    int idx = gtk_list_box_row_get_index(row);
    if (idx >= 0 && (size_t)idx < a->n_active)
        run_clean_id(a, a->active[idx].id);
}

static void on_clean_active_clicked(GtkButton *btn, gpointer ud) {
    (void)btn;
    App *a = ud;
    if (!a->selected_id[0]) return;
    run_clean_id(a, a->selected_id);
}

static void resolve_manual_input(App *a, const char *text) {
    a->has_manual = false;
    gtk_widget_set_sensitive(a->btn_clean_manual, FALSE);
    gtk_widget_remove_css_class(a->lbl_match, "match-ok");
    gtk_widget_add_css_class(a->lbl_match, "match-err");

    if (!text || !text[0]) {
        gtk_label_set_text(GTK_LABEL(a->lbl_match), "UUID, oturum adı ya da ekran görüntüsü (Ctrl+V / sürükle-bırak).");
        return;
    }

    if (agy_lookup_session(text, &a->manual)) {
        a->has_manual = true;
        char buf[TITLE_MAX + 64];
        snprintf(buf, sizeof(buf), "Eşleşti: %s  (%u tool)", a->manual.title, a->manual.pending);
        gtk_label_set_text(GTK_LABEL(a->lbl_match), buf);
        gtk_widget_remove_css_class(a->lbl_match, "match-err");
        gtk_widget_add_css_class(a->lbl_match, "match-ok");
        gtk_widget_set_sensitive(a->btn_clean_manual, TRUE);
    } else {
        gtk_label_set_text(GTK_LABEL(a->lbl_match), "Eşleşen oturum bulunamadı.");
    }
}

static void on_query_changed(GtkEditable *ed, gpointer ud) {
    App *a = ud;
    const char *txt = gtk_editable_get_text(ed);
    if (agy_is_image_path(txt)) return; /* wait for Enter or picker for OCR */
    resolve_manual_input(a, txt);
}

static void on_clean_manual_clicked(GtkWidget *w, gpointer ud) {
    (void)w;
    App *a = ud;
    const char *txt = gtk_editable_get_text(GTK_EDITABLE(a->entry_query));
    if (!a->has_manual) resolve_manual_input(a, txt);
    if (!a->has_manual) {
        set_status(a, "Eşleşen oturum yok.", "status-warn");
        return;
    }
    run_clean_id(a, a->manual.id);
    resolve_manual_input(a, a->manual.id);
}

static void handle_image_file(App *a, const char *path) {
    char ocr[512] = {0};
    if (!agy_ocr_image(path, ocr, sizeof(ocr))) {
        set_status(a, "Görselden metin okunamadı.", "status-warn");
        return;
    }
    gtk_editable_set_text(GTK_EDITABLE(a->entry_query), ocr);
    resolve_manual_input(a, ocr);
    if (a->has_manual)
        set_status(a, "Görsel okundu ve oturum eşleşti. Temizlemek için bas.", "status-ok");
    else
        set_status(a, "Görsel okundu ama oturum bulunamadı.", "status-warn");
}

static void on_file_picked(GObject *src, GAsyncResult *res, gpointer ud) {
    App *a = ud;
    GFile *f = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!f) return;
    char *p = g_file_get_path(f);
    if (p) { handle_image_file(a, p); g_free(p); }
    g_object_unref(f);
}

static void on_pick_image_clicked(GtkButton *btn, gpointer ud) {
    (void)btn;
    App *a = ud;
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Oturum Ekran Görüntüsü Seç");
    gtk_file_dialog_open(dlg, GTK_WINDOW(a->win), NULL, on_file_picked, a);
    g_object_unref(dlg);
}

static void on_clipboard_texture(GObject *src, GAsyncResult *res, gpointer ud) {
    App *a = ud;
    GdkTexture *tex = gdk_clipboard_read_texture_finish(GDK_CLIPBOARD(src), res, NULL);
    if (!tex) return;
    char tmp[] = "/tmp/agy_temizle_clip_XXXXXX.png";
    int fd = mkstemps(tmp, 4);
    if (fd >= 0) {
        close(fd);
        if (gdk_texture_save_to_png(tex, tmp)) handle_image_file(a, tmp);
        unlink(tmp);
    }
    g_object_unref(tex);
}

static gboolean on_key_pressed(GtkEventControllerKey *ctrl, guint keyval, guint keycode, GdkModifierType state, gpointer ud) {
    (void)ctrl; (void)keycode;
    App *a = ud;
    if ((state & GDK_CONTROL_MASK) && (keyval == GDK_KEY_v || keyval == GDK_KEY_V)) {
        GdkClipboard *cb = gdk_display_get_clipboard(gdk_display_get_default());
        GdkContentFormats *fmts = gdk_clipboard_get_formats(cb);
        if (gdk_content_formats_contain_gtype(fmts, GDK_TYPE_TEXTURE)) {
            gdk_clipboard_read_texture_async(cb, NULL, on_clipboard_texture, a);
            return TRUE;
        }
    }
    return FALSE;
}

static gboolean on_file_drop(GtkDropTarget *dt, const GValue *val, double x, double y, gpointer ud) {
    (void)dt; (void)x; (void)y;
    App *a = ud;
    if (!G_VALUE_HOLDS(val, G_TYPE_FILE)) return FALSE;
    GFile *f = g_value_get_object(val);
    char *p = g_file_get_path(f);
    if (p) { handle_image_file(a, p); g_free(p); return TRUE; }
    return FALSE;
}

static void switch_tab(App *a, const char *name) {
    gtk_stack_set_visible_child_name(GTK_STACK(a->stack), name);
    bool is_clean = strcmp(name, "clean") == 0;
    if (is_clean) {
        gtk_widget_add_css_class(a->btn_tab_clean, "active");
        gtk_widget_remove_css_class(a->btn_tab_stats, "active");
    } else {
        gtk_widget_remove_css_class(a->btn_tab_clean, "active");
        gtk_widget_add_css_class(a->btn_tab_stats, "active");
        refresh_stats(a);
    }
}

static void on_tab_clean(GtkButton *b, gpointer ud) { (void)b; switch_tab(ud, "clean"); }
static void on_tab_stats(GtkButton *b, gpointer ud) { (void)b; switch_tab(ud, "stats"); }

static gboolean poll_active(gpointer ud) {
    refresh_active(ud);
    return G_SOURCE_CONTINUE;
}

static GtkWidget *make_kpi(const char *label, GtkWidget **val_out) {
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_add_css_class(card, "card");
    gtk_widget_set_hexpand(card, TRUE);
    GtkWidget *v = gtk_label_new("0");
    gtk_label_set_xalign(GTK_LABEL(v), 0.0f);
    gtk_widget_add_css_class(v, "kpi-val");
    GtkWidget *l = gtk_label_new(label);
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    gtk_widget_add_css_class(l, "kpi-lbl");
    gtk_box_append(GTK_BOX(card), v);
    gtk_box_append(GTK_BOX(card), l);
    *val_out = v;
    return card;
}

static void on_activate(GtkApplication *gtk_app, gpointer ud) {
    App *a = ud;

    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css, APP_CSS);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    a->win = gtk_application_window_new(gtk_app);
    gtk_window_set_title(GTK_WINDOW(a->win), "agy-temizle");
    gtk_window_set_default_size(GTK_WINDOW(a->win), 520, 560);

    /* Key + Drag&Drop controllers */
    GtkEventController *kc = gtk_event_controller_key_new();
    g_signal_connect(kc, "key-pressed", G_CALLBACK(on_key_pressed), a);
    gtk_widget_add_controller(a->win, kc);

    GtkDropTarget *dt = gtk_drop_target_new(G_TYPE_FILE, GDK_ACTION_COPY);
    g_signal_connect(dt, "drop", G_CALLBACK(on_file_drop), a);
    gtk_widget_add_controller(a->win, GTK_EVENT_CONTROLLER(dt));

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(GTK_WINDOW(a->win), root);

    /* Topbar */
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(top, "topbar");
    GtkWidget *brand_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_hexpand(brand_box, TRUE);
    GtkWidget *brand = gtk_label_new("agy-temizle");
    gtk_label_set_xalign(GTK_LABEL(brand), 0.0f);
    gtk_widget_add_css_class(brand, "brand");
    GtkWidget *sub = gtk_label_new("Tool calls bağlamdan silinir, DB korunur");
    gtk_label_set_xalign(GTK_LABEL(sub), 0.0f);
    gtk_widget_add_css_class(sub, "sub");
    gtk_box_append(GTK_BOX(brand_box), brand);
    gtk_box_append(GTK_BOX(brand_box), sub);

    GtkWidget *seg = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_add_css_class(seg, "seg");
    a->btn_tab_clean = gtk_button_new_with_label("Temizle");
    a->btn_tab_stats = gtk_button_new_with_label("İstatistik");
    gtk_widget_add_css_class(a->btn_tab_clean, "active");
    g_signal_connect(a->btn_tab_clean, "clicked", G_CALLBACK(on_tab_clean), a);
    g_signal_connect(a->btn_tab_stats, "clicked", G_CALLBACK(on_tab_stats), a);
    gtk_box_append(GTK_BOX(seg), a->btn_tab_clean);
    gtk_box_append(GTK_BOX(seg), a->btn_tab_stats);

    gtk_box_append(GTK_BOX(top), brand_box);
    gtk_box_append(GTK_BOX(top), seg);
    gtk_box_append(GTK_BOX(root), top);

    /* Stack */
    a->stack = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(a->stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    gtk_stack_set_transition_duration(GTK_STACK(a->stack), 120);
    gtk_widget_set_vexpand(a->stack, TRUE);
    gtk_box_append(GTK_BOX(root), a->stack);

    /* Page 1: Clean */
    GtkWidget *p_clean = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_add_css_class(p_clean, "body");

    GtkWidget *sec1 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(sec1, "card");
    a->active_heading = gtk_label_new("AÇIK TERMİNAL OTURUMU");
    gtk_label_set_xalign(GTK_LABEL(a->active_heading), 0.0f);
    gtk_widget_add_css_class(a->active_heading, "section-lbl");

    a->active_list = gtk_list_box_new();
    gtk_widget_add_css_class(a->active_list, "slist");
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(a->active_list), GTK_SELECTION_SINGLE);
    g_signal_connect(a->active_list, "row-selected", G_CALLBACK(on_active_selected), a);
    g_signal_connect(a->active_list, "row-activated", G_CALLBACK(on_active_activated), a);

    a->btn_clean_active = gtk_button_new_with_label("Tool Call'ları Temizle");
    gtk_widget_add_css_class(a->btn_clean_active, "btn-primary");
    g_signal_connect(a->btn_clean_active, "clicked", G_CALLBACK(on_clean_active_clicked), a);

    gtk_box_append(GTK_BOX(sec1), a->active_heading);
    gtk_box_append(GTK_BOX(sec1), a->active_list);
    gtk_box_append(GTK_BOX(sec1), a->btn_clean_active);

    GtkWidget *sec2 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(sec2, "card");
    GtkWidget *h2 = gtk_label_new("MANUEL HEDEF (UUID / OTURUM ADI / GÖRSEL)");
    gtk_label_set_xalign(GTK_LABEL(h2), 0.0f);
    gtk_widget_add_css_class(h2, "section-lbl");

    GtkWidget *qrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    a->entry_query = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(a->entry_query), "Oturum adı, UUID yaz veya ekran görüntüsü yapıştır...");
    gtk_widget_set_hexpand(a->entry_query, TRUE);
    g_signal_connect(a->entry_query, "changed", G_CALLBACK(on_query_changed), a);
    g_signal_connect(a->entry_query, "activate", G_CALLBACK(on_clean_manual_clicked), a);

    GtkWidget *btn_img = gtk_button_new_with_label("Görsel");
    gtk_widget_add_css_class(btn_img, "btn-ghost");
    g_signal_connect(btn_img, "clicked", G_CALLBACK(on_pick_image_clicked), a);

    gtk_box_append(GTK_BOX(qrow), a->entry_query);
    gtk_box_append(GTK_BOX(qrow), btn_img);

    a->lbl_match = gtk_label_new("UUID, oturum adı ya da ekran görüntüsü (Ctrl+V / sürükle-bırak).");
    gtk_label_set_xalign(GTK_LABEL(a->lbl_match), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(a->lbl_match), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(a->lbl_match, "match-err");

    a->btn_clean_manual = gtk_button_new_with_label("Hedef Oturumu Temizle");
    gtk_widget_add_css_class(a->btn_clean_manual, "btn-ghost");
    gtk_widget_set_sensitive(a->btn_clean_manual, FALSE);
    g_signal_connect(a->btn_clean_manual, "clicked", G_CALLBACK(on_clean_manual_clicked), a);

    gtk_box_append(GTK_BOX(sec2), h2);
    gtk_box_append(GTK_BOX(sec2), qrow);
    gtk_box_append(GTK_BOX(sec2), a->lbl_match);
    gtk_box_append(GTK_BOX(sec2), a->btn_clean_manual);

    gtk_box_append(GTK_BOX(p_clean), sec1);
    gtk_box_append(GTK_BOX(p_clean), sec2);
    gtk_stack_add_named(GTK_STACK(a->stack), p_clean, "clean");

    /* Page 2: Stats */
    GtkWidget *p_stats = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_add_css_class(p_stats, "body");

    GtkWidget *kpis = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(kpis), make_kpi("Temizlenen Tool", &a->kpi_calls));
    gtk_box_append(GTK_BOX(kpis), make_kpi("Açılan Token", &a->kpi_tokens));
    gtk_box_append(GTK_BOX(kpis), make_kpi("İşlem", &a->kpi_runs));
    gtk_box_append(GTK_BOX(p_stats), kpis);

    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(sc, TRUE);
    a->stats_list = gtk_list_box_new();
    gtk_widget_add_css_class(a->stats_list, "slist");
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(a->stats_list), GTK_SELECTION_NONE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), a->stats_list);
    gtk_box_append(GTK_BOX(p_stats), sc);
    gtk_stack_add_named(GTK_STACK(a->stack), p_stats, "stats");

    /* Status bar */
    a->lbl_status = gtk_label_new("Hazır.");
    gtk_label_set_xalign(GTK_LABEL(a->lbl_status), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(a->lbl_status), TRUE);
    gtk_widget_add_css_class(a->lbl_status, "status");
    gtk_box_append(GTK_BOX(root), a->lbl_status);

    refresh_active(a);
    refresh_stats(a);
    g_timeout_add_seconds(2, poll_active, a);

    gtk_window_present(GTK_WINDOW(a->win));
}

int main(int argc, char **argv) {
    /* Hızlı CLI modu: ./agy-temizle --temizle <uuid|isim|gorsel> veya --aktif */
    if (argc >= 2 && strcmp(argv[1], "--aktif") == 0) {
        Session s[MAX_SESSIONS];
        size_t n = agy_find_active(s, MAX_SESSIONS);
        for (size_t i = 0; i < n; i++)
            printf("%s\t%u\t%s\n", s[i].id, s[i].pending, s[i].title);
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "--temizle") == 0) {
        Session s;
        if (!agy_lookup_session(argv[2], &s)) {
            fprintf(stderr, "Bulunamadı: %s\n", argv[2]);
            return 1;
        }
        CleanResult r = agy_clean_session(s.id);
        printf("[%s] %s\n", r.title, r.msg);
        return (r.err == 0 || r.err == 3) ? 0 : 1;
    }

    App app = {0};
    GtkApplication *gtk_app = gtk_application_new("tr.void0x14.agy_temizle", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(gtk_app, "activate", G_CALLBACK(on_activate), &app);
    int st = g_application_run(G_APPLICATION(gtk_app), argc, argv);
    g_object_unref(gtk_app);
    return st;
}
