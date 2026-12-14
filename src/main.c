#include <adwaita.h>
#include <libsoup/soup.h>
#include <stdarg.h>
#include "parser.h"

/* --- Обёртка элемента списка для GtkListView / GListStore --- */
#define RAYLET_TYPE_PROFILE_ITEM (raylet_profile_item_get_type())
G_DECLARE_FINAL_TYPE(ProfileItem, raylet_profile_item, RAYLET, PROFILE_ITEM, GObject)

struct _ProfileItem {
    GObject parent_instance;
    ProxyProfile *profile;
    char *ping_text;
    const char *ping_css;
};

G_DEFINE_FINAL_TYPE(ProfileItem, raylet_profile_item, G_TYPE_OBJECT)

static void raylet_profile_item_finalize(GObject *obj) {
    ProfileItem *self = RAYLET_PROFILE_ITEM(obj);
    proxy_profile_free(self->profile);
    g_free(self->ping_text);
    G_OBJECT_CLASS(raylet_profile_item_parent_class)->finalize(obj);
}

static void raylet_profile_item_class_init(ProfileItemClass *klass) {
    G_OBJECT_CLASS(klass)->finalize = raylet_profile_item_finalize;
}

static void raylet_profile_item_init(ProfileItem *self) {
    (void)self;
}

static ProfileItem *profile_item_new(ProxyProfile *p) {
    ProfileItem *item = g_object_new(RAYLET_TYPE_PROFILE_ITEM, NULL);
    item->profile = p;
    return item;
}

/* --- Состояние приложения --- */
typedef struct {
    GtkWidget *window;
    GtkWidget *power_btn;
    GtkWidget *status_label;

    GListStore *store;
    GtkSingleSelection *selection;
    GtkWidget *list_view;

    // Карточка подписки
    GtkWidget *sub_card;
    GtkWidget *sub_title_label;
    GtkWidget *sub_info_label;
    GtkWidget *sub_progress;
    GtkWidget *refresh_btn;

    // Журнал клиента и Xray
    GString *log_buf;
    GtkWidget *log_window;
    GtkTextBuffer *log_text_buffer;
    GtkWidget *log_text_view;

    ProxyProfile *selected;
    GSubprocess *xray_proc;
    GCancellable *xray_cancellable;
    gboolean connected;

    AppConfig cfg;
    char *config_dir;
    char *runtime_cfg_path;
    char *profiles_path;
    char *state_path;
    char *env_path;
} AppState;

/* --- Логирование клиента --- */
static void app_log(AppState *st, const char *fmt, ...) G_GNUC_PRINTF(2, 3);

static void app_log(AppState *st, const char *fmt, ...) {
    if (!st || !st->log_buf) return;

    va_list args;
    va_start(args, fmt);
    g_autofree char *msg = g_strdup_vprintf(fmt, args);
    va_end(args);

    g_autoptr(GDateTime) now = g_date_time_new_now_local();
    g_autofree char *ts = now ? g_date_time_format(now, "%H:%M:%S") : g_strdup("--:--:--");
    g_autofree char *line = g_strdup_printf("[%s] %s\n", ts, msg);

    if (st->log_buf->len > 131072) {
        g_string_erase(st->log_buf, 0, st->log_buf->len - 65536);
    }
    g_string_append(st->log_buf, line);

    if (st->log_text_buffer) {
        GtkTextIter end;
        gtk_text_buffer_get_end_iter(st->log_text_buffer, &end);
        gtk_text_buffer_insert(st->log_text_buffer, &end, line, -1);

        if (st->log_text_view) {
            gtk_text_buffer_get_end_iter(st->log_text_buffer, &end);
            GtkTextMark *mark = gtk_text_buffer_get_insert(st->log_text_buffer);
            gtk_text_buffer_move_mark(st->log_text_buffer, mark, &end);
            gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(st->log_text_view), mark);
        }
    }
}

static void on_log_window_destroy(GtkWidget *widget, AppState *st) {
    (void)widget;
    st->log_window = NULL;
    st->log_text_buffer = NULL;
    st->log_text_view = NULL;
}

static void on_log_copy_clicked(GtkButton *btn, AppState *st) {
    (void)btn;
    if (!st->log_buf || !st->log_window) return;
    GdkClipboard *cb = gtk_widget_get_clipboard(st->log_window);
    gdk_clipboard_set_text(cb, st->log_buf->str);
    app_log(st, "Логи скопированы в буфер обмена");
}

static void on_log_clear_clicked(GtkButton *btn, AppState *st) {
    (void)btn;
    if (st->log_buf) g_string_truncate(st->log_buf, 0);
    if (st->log_text_buffer) {
        gtk_text_buffer_set_text(st->log_text_buffer, "", 0);
    }
    app_log(st, "Журнал очищен");
}

static void open_logs_window(AppState *st) {
    if (st->log_window) {
        gtk_window_present(GTK_WINDOW(st->log_window));
        return;
    }

    st->log_window = adw_window_new();
    gtk_window_set_title(GTK_WINDOW(st->log_window), "Логи Raylet");
    gtk_window_set_default_size(GTK_WINDOW(st->log_window), 680, 440);
    g_signal_connect(st->log_window, "destroy", G_CALLBACK(on_log_window_destroy), st);

    GtkWidget *tv = adw_toolbar_view_new();
    GtkWidget *hb = adw_header_bar_new();

    GtkWidget *copy_btn = gtk_button_new_from_icon_name("edit-copy-symbolic");
    gtk_widget_set_tooltip_text(copy_btn, "Копировать все логи");
    g_signal_connect(copy_btn, "clicked", G_CALLBACK(on_log_copy_clicked), st);
    adw_header_bar_pack_start(ADW_HEADER_BAR(hb), copy_btn);

    GtkWidget *clear_btn = gtk_button_new_from_icon_name("user-trash-symbolic");
    gtk_widget_set_tooltip_text(clear_btn, "Очистить логи");
    g_signal_connect(clear_btn, "clicked", G_CALLBACK(on_log_clear_clicked), st);
    adw_header_bar_pack_start(ADW_HEADER_BAR(hb), clear_btn);

    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(tv), hb);

    st->log_text_view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(st->log_text_view), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(st->log_text_view), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(st->log_text_view), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(st->log_text_view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(st->log_text_view), 12);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(st->log_text_view), 12);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(st->log_text_view), 10);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(st->log_text_view), 10);

    st->log_text_buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(st->log_text_view));
    if (st->log_buf && st->log_buf->len > 0) {
        gtk_text_buffer_set_text(st->log_text_buffer, st->log_buf->str, (gint)st->log_buf->len);
    }

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_widget_set_hexpand(scroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), st->log_text_view);

    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(tv), scroll);
    adw_window_set_content(ADW_WINDOW(st->log_window), tv);
    gtk_window_present(GTK_WINDOW(st->log_window));

    GtkTextIter end;
    gtk_text_buffer_get_end_iter(st->log_text_buffer, &end);
    GtkTextMark *mark = gtk_text_buffer_get_insert(st->log_text_buffer);
    gtk_text_buffer_move_mark(st->log_text_buffer, mark, &end);
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(st->log_text_view), mark);
}

static void apply_app_css(void) {
    static gboolean applied = FALSE;
    if (applied) return;
    applied = TRUE;

    const char *css =
        "listview.raylet-list {"
        "  background-color: @card_bg_color;"
        "  border-radius: 12px;"
        "}"
        "listview.raylet-list > row {"
        "  padding: 0;"
        "  margin: 0;"
        "  min-height: 50px;"
        "  background-color: transparent;"
        "  transition: background-color 150ms ease;"
        "}"
        "listview.raylet-list > row:hover {"
        "  background-color: alpha(@window_fg_color, 0.04);"
        "}"
        "listview.raylet-list > row:selected {"
        "  background-color: alpha(@accent_bg_color, 0.18);"
        "}"
        "listview.raylet-list > row:selected:hover {"
        "  background-color: alpha(@accent_bg_color, 0.24);"
        "}";

    g_autoptr(GtkCssProvider) provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, css);
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

static char *find_xray_binary(void) {
    char *in_path = g_find_program_in_path("xray");
    if (in_path) return in_path;
    if (g_file_test("/usr/local/bin/xray", G_FILE_TEST_IS_EXECUTABLE)) {
        return g_strdup("/usr/local/bin/xray");
    }
    return g_strdup("/usr/bin/xray");
}

static void write_proxy_env_file(AppState *st, gboolean enable) {
    if (!enable || st->cfg.mode != PROXY_MODE_SYSTEM) {
        g_file_set_contents(st->env_path,
            "unset http_proxy https_proxy HTTP_PROXY HTTPS_PROXY all_proxy ALL_PROXY\n",
            -1, NULL);
        return;
    }

    g_autofree char *content = g_strdup_printf(
        "export http_proxy=\"http://127.0.0.1:%d\"\n"
        "export https_proxy=\"http://127.0.0.1:%d\"\n"
        "export HTTP_PROXY=\"http://127.0.0.1:%d\"\n"
        "export HTTPS_PROXY=\"http://127.0.0.1:%d\"\n"
        "export all_proxy=\"socks5h://127.0.0.1:%d\"\n"
        "export ALL_PROXY=\"socks5h://127.0.0.1:%d\"\n",
        st->cfg.http_port, st->cfg.http_port,
        st->cfg.http_port, st->cfg.http_port,
        st->cfg.socks_port, st->cfg.socks_port);
    g_file_set_contents(st->env_path, content, -1, NULL);
}

static void apply_system_proxy(AppState *st, gboolean enable) {
    write_proxy_env_file(st, enable);

    GSettingsSchemaSource *src = g_settings_schema_source_get_default();
    g_autoptr(GSettingsSchema) schema = src ? g_settings_schema_source_lookup(src, "org.gnome.system.proxy", TRUE) : NULL;
    if (!schema) return;

    g_autoptr(GSettings) proxy = g_settings_new("org.gnome.system.proxy");
    if (enable && st->cfg.mode == PROXY_MODE_SYSTEM) {
        g_autoptr(GSettings) http = g_settings_new("org.gnome.system.proxy.http");
        g_autoptr(GSettings) https = g_settings_new("org.gnome.system.proxy.https");
        g_autoptr(GSettings) socks = g_settings_new("org.gnome.system.proxy.socks");

        g_settings_set_string(http, "host", "127.0.0.1");
        g_settings_set_int(http, "port", st->cfg.http_port);
        g_settings_set_string(https, "host", "127.0.0.1");
        g_settings_set_int(https, "port", st->cfg.http_port);
        g_settings_set_string(socks, "host", "127.0.0.1");
        g_settings_set_int(socks, "port", st->cfg.socks_port);
        g_settings_set_string(proxy, "mode", "manual");
        app_log(st, "Системный прокси включён (HTTP:%d, SOCKS:%d)", st->cfg.http_port, st->cfg.socks_port);
    } else {
        g_settings_set_string(proxy, "mode", "none");
        app_log(st, "Системный прокси отключён");
    }
}

/* --- Чтение вывода процесса Xray в лог клиента --- */
static void on_xray_log_line(GObject *source, GAsyncResult *res, gpointer user_data) {
    AppState *st = user_data;
    GDataInputStream *dis = G_DATA_INPUT_STREAM(source);
    g_autoptr(GError) err = NULL;
    gsize len = 0;
    g_autofree char *line = g_data_input_stream_read_line_finish_utf8(dis, res, &len, &err);

    if (line) {
        g_strstrip(line);
        if (*line) {
            app_log(st, "[xray] %s", line);
        }
        g_data_input_stream_read_line_async(dis, G_PRIORITY_DEFAULT, st->xray_cancellable, on_xray_log_line, st);
    } else {
        g_object_unref(dis);
    }
}

static void stop_xray_proc_only(AppState *st) {
    if (st->xray_cancellable) {
        g_cancellable_cancel(st->xray_cancellable);
        g_clear_object(&st->xray_cancellable);
    }
    if (st->xray_proc) {
        app_log(st, "Остановка процесса Xray...");
        g_subprocess_force_exit(st->xray_proc);
        g_subprocess_wait(st->xray_proc, NULL, NULL);
        g_clear_object(&st->xray_proc);
    }
}

static void stop_xray(AppState *st) {
    stop_xray_proc_only(st);
    apply_system_proxy(st, FALSE);
    st->connected = FALSE;
    if (st->power_btn) {
        gtk_button_set_label(GTK_BUTTON(st->power_btn), "Подключить");
        gtk_widget_remove_css_class(st->power_btn, "destructive-action");
        gtk_widget_add_css_class(st->power_btn, "suggested-action");
    }
    if (st->status_label) {
        gtk_label_set_text(GTK_LABEL(st->status_label), "Отключено");
    }
}

static gboolean start_or_switch_xray(AppState *st) {
    if (!st->selected) {
        gtk_label_set_text(GTK_LABEL(st->status_label), "Сначала выберите сервер");
        app_log(st, "Попытка подключения без выбранного сервера");
        return FALSE;
    }

    app_log(st, "Генерация конфига для %s (%s:%d, %s)",
            st->selected->name, st->selected->host, st->selected->port,
            st->selected->protocol_info ? st->selected->protocol_info : "");

    g_autoptr(GError) err = NULL;
    if (!generate_xray_config(st->selected, &st->cfg, st->runtime_cfg_path, &err)) {
        gtk_label_set_text(GTK_LABEL(st->status_label), err->message);
        app_log(st, "Ошибка генерации конфига: %s", err->message);
        return FALSE;
    }

    stop_xray_proc_only(st);

    g_autofree char *xray_bin = find_xray_binary();
    g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new(
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_MERGE);
    g_subprocess_launcher_setenv(launcher, "XRAY_LOCATION_ASSET", "/usr/local/share/xray", TRUE);

    if (st->cfg.mode == PROXY_MODE_TUN) {
        app_log(st, "Запуск Xray в режиме TUN через pkexec (%s)", xray_bin);
        const char *argv[] = {"pkexec", "env", "XRAY_LOCATION_ASSET=/usr/local/share/xray",
                              xray_bin, "run", "-c", st->runtime_cfg_path, NULL};
        st->xray_proc = g_subprocess_launcher_spawnv(launcher, argv, &err);
    } else {
        app_log(st, "Запуск Xray (%s)", xray_bin);
        const char *argv[] = {xray_bin, "run", "-c", st->runtime_cfg_path, NULL};
        st->xray_proc = g_subprocess_launcher_spawnv(launcher, argv, &err);
    }

    if (!st->xray_proc) {
        st->connected = FALSE;
        apply_system_proxy(st, FALSE);
        gtk_button_set_label(GTK_BUTTON(st->power_btn), "Подключить");
        gtk_widget_remove_css_class(st->power_btn, "destructive-action");
        gtk_widget_add_css_class(st->power_btn, "suggested-action");
        gtk_label_set_text(GTK_LABEL(st->status_label), err->message);
        app_log(st, "Ошибка запуска Xray: %s", err->message);
        return FALSE;
    }

    GInputStream *stdout_pipe = g_subprocess_get_stdout_pipe(st->xray_proc);
    if (stdout_pipe) {
        st->xray_cancellable = g_cancellable_new();
        GDataInputStream *dis = g_data_input_stream_new(stdout_pipe);
        g_data_input_stream_read_line_async(dis, G_PRIORITY_DEFAULT, st->xray_cancellable, on_xray_log_line, st);
    }

    apply_system_proxy(st, TRUE);
    st->connected = TRUE;
    gtk_button_set_label(GTK_BUTTON(st->power_btn), "Отключить");
    gtk_widget_remove_css_class(st->power_btn, "suggested-action");
    gtk_widget_add_css_class(st->power_btn, "destructive-action");

    const char *mode_tag = (st->cfg.mode == PROXY_MODE_TUN) ? "TUN" :
                           (st->cfg.mode == PROXY_MODE_SYSTEM) ? "System" : "Local";
    g_autofree char *msg = g_strdup_printf("Подключено [%s]: %s", mode_tag, st->selected->name);
    gtk_label_set_text(GTK_LABEL(st->status_label), msg);
    app_log(st, "Подключено [%s]: %s", mode_tag, st->selected->name);
    return TRUE;
}

static void update_sub_card_ui(AppState *st) {
    gboolean has_sub = (st->cfg.sub_url && *st->cfg.sub_url);
    gtk_widget_set_visible(st->sub_card, has_sub);
    gtk_widget_set_visible(st->refresh_btn, has_sub);
    if (!has_sub) return;

    gtk_label_set_text(GTK_LABEL(st->sub_title_label),
                       (st->cfg.sub_title && *st->cfg.sub_title) ? st->cfg.sub_title : "Активная подписка");

    guint64 used = st->cfg.sub_upload + st->cfg.sub_download;
    g_autofree char *used_str = g_format_size(used);
    g_autofree char *total_str = st->cfg.sub_total > 0 ? g_format_size(st->cfg.sub_total) : g_strdup("∞");

    g_autofree char *exp_str = NULL;
    if (st->cfg.sub_expire > 0) {
        g_autoptr(GDateTime) dt = g_date_time_new_from_unix_local(st->cfg.sub_expire);
        exp_str = dt ? g_date_time_format(dt, "до %d.%m.%Y") : g_strdup("");
    } else {
        exp_str = g_strdup("бессрочно");
    }

    g_autofree char *info = g_strdup_printf("%s / %s  •  %s", used_str, total_str, exp_str);
    gtk_label_set_text(GTK_LABEL(st->sub_info_label), info);

    if (st->cfg.sub_total > 0) {
        double frac = (double)used / (double)st->cfg.sub_total;
        if (frac > 1.0) frac = 1.0;
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(st->sub_progress), frac);
        gtk_widget_set_visible(st->sub_progress, TRUE);
    } else {
        gtk_widget_set_visible(st->sub_progress, FALSE);
    }
}

static void persist_store_profiles(AppState *st) {
    guint n = g_list_model_get_n_items(G_LIST_MODEL(st->store));
    GList *tmp = NULL;
    for (guint i = 0; i < n; i++) {
        g_autoptr(ProfileItem) item = g_list_model_get_item(G_LIST_MODEL(st->store), i);
        tmp = g_list_prepend(tmp, item->profile);
    }
    tmp = g_list_reverse(tmp);
    save_profiles_to_file(tmp, st->profiles_path, NULL);
    g_list_free(tmp);
}

static void notify_item_updated(AppState *st, ProfileItem *item) {
    guint pos = 0;
    if (g_list_store_find(st->store, item, &pos)) {
        g_list_model_items_changed(G_LIST_MODEL(st->store), pos, 1, 1);
    }
}

static void copy_profile_json_to_clipboard(AppState *st, const ProxyProfile *profile) {
    if (!profile) return;
    g_autoptr(GError) err = NULL;
    g_autofree char *json = generate_xray_config_string(profile, &st->cfg, &err);
    if (!json) {
        app_log(st, "Ошибка генерации JSON для %s: %s", profile->name, err ? err->message : "неизвестно");
        gtk_label_set_text(GTK_LABEL(st->status_label), "Ошибка генерации JSON");
        return;
    }

    GdkClipboard *cb = gtk_widget_get_clipboard(st->window);
    gdk_clipboard_set_text(cb, json);
    app_log(st, "JSON-конфиг для %s скопирован в буфер обмена", profile->name);
    gtk_label_set_text(GTK_LABEL(st->status_label), "JSON скопирован в буфер");
}

/* --- Редактирование и просмотр сырой ссылки сервера (ПКМ) --- */
typedef struct {
    AppState *st;
    ProfileItem *item;
    AdwDialog *dlg;
    GtkTextBuffer *buf;
    GtkWidget *err_label;
} EditUriCtx;

static void on_edit_uri_ctx_free(gpointer data) {
    EditUriCtx *ctx = data;
    g_object_unref(ctx->item);
    g_free(ctx);
}

static void on_edit_uri_copy_clicked(GtkButton *btn, EditUriCtx *ctx) {
    (void)btn;
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(ctx->buf, &start, &end);
    g_autofree char *text = gtk_text_buffer_get_text(ctx->buf, &start, &end, FALSE);
    GdkClipboard *cb = gtk_widget_get_clipboard(ctx->st->window);
    gdk_clipboard_set_text(cb, text);
    app_log(ctx->st, "Ссылка сервера скопирована в буфер");
}

static void on_edit_uri_copy_json_clicked(GtkButton *btn, EditUriCtx *ctx) {
    (void)btn;
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(ctx->buf, &start, &end);
    g_autofree char *text = gtk_text_buffer_get_text(ctx->buf, &start, &end, FALSE);
    g_strstrip(text);

    ProxyProfile *parsed = parse_single_uri(text);
    if (!parsed) {
        gtk_label_set_text(GTK_LABEL(ctx->err_label), "Некорректная ссылка — невозможно собрать JSON");
        gtk_widget_set_visible(ctx->err_label, TRUE);
        return;
    }

    gtk_widget_set_visible(ctx->err_label, FALSE);
    copy_profile_json_to_clipboard(ctx->st, parsed);
    proxy_profile_free(parsed);
}

static void on_edit_uri_save_clicked(GtkButton *btn, EditUriCtx *ctx) {
    (void)btn;
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(ctx->buf, &start, &end);
    g_autofree char *text = gtk_text_buffer_get_text(ctx->buf, &start, &end, FALSE);
    g_strstrip(text);

    ProxyProfile *updated = parse_single_uri(text);
    if (!updated) {
        gtk_label_set_text(GTK_LABEL(ctx->err_label), "Некорректная ссылка (поддерживаются vless:// и trojan://)");
        gtk_widget_set_visible(ctx->err_label, TRUE);
        return;
    }

    gboolean was_selected = (ctx->st->selected == ctx->item->profile);
    proxy_profile_free(ctx->item->profile);
    ctx->item->profile = updated;
    g_clear_pointer(&ctx->item->ping_text, g_free);
    ctx->item->ping_css = NULL;

    if (was_selected) {
        ctx->st->selected = updated;
        g_free(ctx->st->cfg.selected_uri);
        ctx->st->cfg.selected_uri = g_strdup(updated->raw_uri);
        app_config_save(&ctx->st->cfg, ctx->st->state_path, NULL);
    }

    notify_item_updated(ctx->st, ctx->item);
    persist_store_profiles(ctx->st);
    app_log(ctx->st, "Обновлён сервер: %s (%s:%d)", updated->name, updated->host, updated->port);

    if (was_selected && ctx->st->connected) {
        start_or_switch_xray(ctx->st);
    }

    adw_dialog_close(ctx->dlg);
}

static void open_edit_uri_dialog(AppState *st, ProfileItem *item) {
    if (!item || !item->profile) return;

    AdwDialog *dlg = adw_dialog_new();
    adw_dialog_set_title(dlg, "Ссылка сервера");
    adw_dialog_set_content_width(dlg, 520);

    GtkWidget *tv = adw_toolbar_view_new();
    GtkWidget *hb = adw_header_bar_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(tv), hb);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(box, 14);
    gtk_widget_set_margin_bottom(box, 16);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);

    GtkWidget *hint = gtk_label_new("Вы можете просмотреть, скопировать URI/JSON или изменить параметры ссылки:");
    gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
    gtk_widget_set_halign(hint, GTK_ALIGN_START);
    gtk_widget_add_css_class(hint, "caption");
    gtk_widget_add_css_class(hint, "dim-label");

    GtkWidget *frame = gtk_frame_new(NULL);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_size_request(scroll, -1, 130);

    GtkWidget *text_view = gtk_text_view_new();
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(text_view), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(text_view), GTK_WRAP_CHAR);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(text_view), 8);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(text_view), 8);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(text_view), 10);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(text_view), 10);

    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(text_view));
    gtk_text_buffer_set_text(buf, item->profile->raw_uri ? item->profile->raw_uri : "", -1);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), text_view);
    gtk_frame_set_child(GTK_FRAME(frame), scroll);

    GtkWidget *err_label = gtk_label_new("");
    gtk_widget_set_halign(err_label, GTK_ALIGN_START);
    gtk_widget_add_css_class(err_label, "caption");
    gtk_widget_add_css_class(err_label, "error");
    gtk_widget_set_visible(err_label, FALSE);

    GtkWidget *btn_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(btn_box, GTK_ALIGN_END);

    GtkWidget *copy_json_btn = gtk_button_new_with_label("Копировать JSON");
    GtkWidget *copy_btn = gtk_button_new_with_label("Копировать URI");
    GtkWidget *save_btn = gtk_button_new_with_label("Сохранить");
    gtk_widget_add_css_class(save_btn, "suggested-action");

    gtk_box_append(GTK_BOX(btn_box), copy_json_btn);
    gtk_box_append(GTK_BOX(btn_box), copy_btn);
    gtk_box_append(GTK_BOX(btn_box), save_btn);

    gtk_box_append(GTK_BOX(box), hint);
    gtk_box_append(GTK_BOX(box), frame);
    gtk_box_append(GTK_BOX(box), err_label);
    gtk_box_append(GTK_BOX(box), btn_box);

    EditUriCtx *ctx = g_new0(EditUriCtx, 1);
    ctx->st = st;
    ctx->item = g_object_ref(item);
    ctx->dlg = dlg;
    ctx->buf = buf;
    ctx->err_label = err_label;
    g_object_set_data_full(G_OBJECT(dlg), "edit-ctx", ctx, on_edit_uri_ctx_free);

    g_signal_connect(copy_json_btn, "clicked", G_CALLBACK(on_edit_uri_copy_json_clicked), ctx);
    g_signal_connect(copy_btn, "clicked", G_CALLBACK(on_edit_uri_copy_clicked), ctx);
    g_signal_connect(save_btn, "clicked", G_CALLBACK(on_edit_uri_save_clicked), ctx);

    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(tv), box);
    adw_dialog_set_child(dlg, tv);
    adw_dialog_present(dlg, st->window);
}

typedef struct {
    AppState *st;
    ProfileItem *item;
    GtkWidget *popover;
} RowMenuCtx;

static void on_row_popover_closed(GtkPopover *pop, gpointer user_data) {
    RowMenuCtx *mctx = user_data;
    gtk_widget_unparent(GTK_WIDGET(pop));
    g_object_unref(mctx->item);
    g_free(mctx);
}

static void on_menu_edit_clicked(GtkButton *btn, RowMenuCtx *mctx) {
    (void)btn;
    AppState *st = mctx->st;
    g_autoptr(ProfileItem) item = g_object_ref(mctx->item);
    gtk_popover_popdown(GTK_POPOVER(mctx->popover));
    open_edit_uri_dialog(st, item);
}

static void on_menu_copy_clicked(GtkButton *btn, RowMenuCtx *mctx) {
    (void)btn;
    if (mctx->item->profile && mctx->item->profile->raw_uri) {
        GdkClipboard *cb = gtk_widget_get_clipboard(mctx->st->window);
        gdk_clipboard_set_text(cb, mctx->item->profile->raw_uri);
        app_log(mctx->st, "Ссылка %s скопирована", mctx->item->profile->name);
    }
    gtk_popover_popdown(GTK_POPOVER(mctx->popover));
}

static void on_menu_copy_json_clicked(GtkButton *btn, RowMenuCtx *mctx) {
    (void)btn;
    if (mctx->item->profile) {
        copy_profile_json_to_clipboard(mctx->st, mctx->item->profile);
    }
    gtk_popover_popdown(GTK_POPOVER(mctx->popover));
}

static void on_menu_delete_clicked(GtkButton *btn, RowMenuCtx *mctx) {
    (void)btn;
    AppState *st = mctx->st;
    guint pos = 0;
    if (g_list_store_find(st->store, mctx->item, &pos)) {
        gboolean was_selected = (st->selected == mctx->item->profile);
        if (was_selected) {
            if (st->connected) stop_xray(st);
            st->selected = NULL;
            g_clear_pointer(&st->cfg.selected_uri, g_free);
            app_config_save(&st->cfg, st->state_path, NULL);
        }
        g_list_store_remove(st->store, pos);
        persist_store_profiles(st);
    }
    gtk_popover_popdown(GTK_POPOVER(mctx->popover));
}

static void on_row_right_click(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data) {
    (void)n_press;
    AppState *st = user_data;
    GtkWidget *hbox = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    ProfileItem *item = g_object_get_data(G_OBJECT(hbox), "item");
    if (!item) return;

    GtkWidget *popover = gtk_popover_new();
    gtk_widget_set_parent(popover, hbox);
    gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
    GdkRectangle rect = {(int)x, (int)y, 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(popover), &rect);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_margin_top(vbox, 4);
    gtk_widget_set_margin_bottom(vbox, 4);
    gtk_widget_set_margin_start(vbox, 4);
    gtk_widget_set_margin_end(vbox, 4);

    GtkWidget *btn_edit = gtk_button_new_with_label("Редактировать / Ссылка");
    gtk_widget_add_css_class(btn_edit, "flat");
    gtk_widget_set_halign(btn_edit, GTK_ALIGN_FILL);

    GtkWidget *btn_copy = gtk_button_new_with_label("Копировать URI");
    gtk_widget_add_css_class(btn_copy, "flat");
    gtk_widget_set_halign(btn_copy, GTK_ALIGN_FILL);

    GtkWidget *btn_copy_json = gtk_button_new_with_label("Копировать JSON");
    gtk_widget_add_css_class(btn_copy_json, "flat");
    gtk_widget_set_halign(btn_copy_json, GTK_ALIGN_FILL);

    GtkWidget *btn_del = gtk_button_new_with_label("Удалить сервер");
    gtk_widget_add_css_class(btn_del, "flat");
    gtk_widget_add_css_class(btn_del, "error");
    gtk_widget_set_halign(btn_del, GTK_ALIGN_FILL);

    gtk_box_append(GTK_BOX(vbox), btn_edit);
    gtk_box_append(GTK_BOX(vbox), btn_copy);
    gtk_box_append(GTK_BOX(vbox), btn_copy_json);
    gtk_box_append(GTK_BOX(vbox), btn_del);
    gtk_popover_set_child(GTK_POPOVER(popover), vbox);

    RowMenuCtx *mctx = g_new0(RowMenuCtx, 1);
    mctx->st = st;
    mctx->item = g_object_ref(item);
    mctx->popover = popover;

    g_signal_connect(popover, "closed", G_CALLBACK(on_row_popover_closed), mctx);
    g_signal_connect(btn_edit, "clicked", G_CALLBACK(on_menu_edit_clicked), mctx);
    g_signal_connect(btn_copy, "clicked", G_CALLBACK(on_menu_copy_clicked), mctx);
    g_signal_connect(btn_copy_json, "clicked", G_CALLBACK(on_menu_copy_json_clicked), mctx);
    g_signal_connect(btn_del, "clicked", G_CALLBACK(on_menu_delete_clicked), mctx);

    gtk_popover_popup(GTK_POPOVER(popover));
}

static void add_profiles_to_ui(AppState *st, GList *new_items, gboolean persist, gboolean replace) {
    if (!new_items) return;

    if (replace) {
        st->selected = NULL;
        g_list_store_remove_all(st->store);
    }

    g_autoptr(GPtrArray) batch = g_ptr_array_new_with_free_func(g_object_unref);
    for (GList *l = new_items; l != NULL; l = l->next) {
        g_ptr_array_add(batch, profile_item_new((ProxyProfile *)l->data));
    }
    g_list_free(new_items);

    guint old_n = g_list_model_get_n_items(G_LIST_MODEL(st->store));
    g_list_store_splice(st->store, old_n, 0, batch->pdata, batch->len);
    app_log(st, "В список загружено серверов: %u", batch->len);

    guint total = g_list_model_get_n_items(G_LIST_MODEL(st->store));
    if (!st->selected && total > 0) {
        guint target_idx = 0;
        if (st->cfg.selected_uri && *st->cfg.selected_uri) {
            for (guint i = 0; i < total; i++) {
                g_autoptr(ProfileItem) item = g_list_model_get_item(G_LIST_MODEL(st->store), i);
                if (g_strcmp0(item->profile->raw_uri, st->cfg.selected_uri) == 0) {
                    target_idx = i;
                    break;
                }
            }
        }
        gtk_single_selection_set_selected(st->selection, target_idx);
        g_autoptr(ProfileItem) sel_item = g_list_model_get_item(G_LIST_MODEL(st->store), target_idx);
        if (sel_item) st->selected = sel_item->profile;
    }

    if (persist) {
        persist_store_profiles(st);
    }
}

/* --- Фабрика строк (протокол + IP на одном уровне, ПКМ, 240 Гц ресайз) --- */
static void on_list_item_setup(GtkSignalListItemFactory *factory, GtkListItem *list_item, gpointer user_data) {
    (void)factory;
    AppState *st = user_data;

    GtkWidget *hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_top(hbox, 6);
    gtk_widget_set_margin_bottom(hbox, 6);
    gtk_widget_set_margin_start(hbox, 12);
    gtk_widget_set_margin_end(hbox, 12);

    GtkGesture *rclick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), 3);
    g_signal_connect(rclick, "pressed", G_CALLBACK(on_row_right_click), st);
    gtk_widget_add_controller(hbox, GTK_EVENT_CONTROLLER(rclick));

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_widget_set_hexpand(vbox, TRUE);
    gtk_widget_set_valign(vbox, GTK_ALIGN_CENTER);
    gtk_widget_set_overflow(vbox, GTK_OVERFLOW_HIDDEN);

    GtkWidget *title = gtk_label_new("");
    gtk_widget_set_halign(title, GTK_ALIGN_START);
    gtk_label_set_single_line_mode(GTK_LABEL(title), TRUE);

    GtkWidget *sub_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_halign(sub_hbox, GTK_ALIGN_START);

    GtkWidget *proto = gtk_label_new("");
    gtk_label_set_single_line_mode(GTK_LABEL(proto), TRUE);
    gtk_widget_add_css_class(proto, "caption");
    gtk_widget_add_css_class(proto, "accent");

    GtkWidget *subtitle = gtk_label_new("");
    gtk_label_set_single_line_mode(GTK_LABEL(subtitle), TRUE);
    gtk_widget_add_css_class(subtitle, "caption");
    gtk_widget_add_css_class(subtitle, "dim-label");

    gtk_box_append(GTK_BOX(sub_hbox), proto);
    gtk_box_append(GTK_BOX(sub_hbox), subtitle);

    gtk_box_append(GTK_BOX(vbox), title);
    gtk_box_append(GTK_BOX(vbox), sub_hbox);

    GtkWidget *ping = gtk_label_new("");
    gtk_widget_set_valign(ping, GTK_ALIGN_CENTER);
    gtk_label_set_single_line_mode(GTK_LABEL(ping), TRUE);
    gtk_widget_add_css_class(ping, "caption");
    gtk_widget_add_css_class(ping, "dim-label");

    gtk_box_append(GTK_BOX(hbox), vbox);
    gtk_box_append(GTK_BOX(hbox), ping);

    g_object_set_data(G_OBJECT(hbox), "title", title);
    g_object_set_data(G_OBJECT(hbox), "proto", proto);
    g_object_set_data(G_OBJECT(hbox), "subtitle", subtitle);
    g_object_set_data(G_OBJECT(hbox), "ping", ping);

    gtk_list_item_set_child(list_item, hbox);
}

static void on_list_item_bind(GtkSignalListItemFactory *factory, GtkListItem *list_item, gpointer user_data) {
    (void)factory;
    (void)user_data;

    GtkWidget *hbox = gtk_list_item_get_child(list_item);
    ProfileItem *item = gtk_list_item_get_item(list_item);
    if (!hbox || !item || !item->profile) return;

    g_object_set_data(G_OBJECT(hbox), "item", item);

    GtkLabel *title = g_object_get_data(G_OBJECT(hbox), "title");
    GtkLabel *proto = g_object_get_data(G_OBJECT(hbox), "proto");
    GtkLabel *subtitle = g_object_get_data(G_OBJECT(hbox), "subtitle");
    GtkWidget *ping = g_object_get_data(G_OBJECT(hbox), "ping");

    gtk_label_set_text(title, item->profile->name);
    gtk_label_set_text(proto, item->profile->protocol_info ? item->profile->protocol_info : "");

    g_autofree char *sub = g_strdup_printf("%s:%d", item->profile->host, item->profile->port);
    gtk_label_set_text(subtitle, sub);

    gtk_widget_remove_css_class(ping, "dim-label");
    gtk_widget_remove_css_class(ping, "success");
    gtk_widget_remove_css_class(ping, "warning");
    gtk_widget_remove_css_class(ping, "error");

    gtk_label_set_text(GTK_LABEL(ping), item->ping_text ? item->ping_text : "");
    gtk_widget_add_css_class(ping, item->ping_css ? item->ping_css : "dim-label");
}

static void on_list_item_unbind(GtkSignalListItemFactory *factory, GtkListItem *list_item, gpointer user_data) {
    (void)factory;
    (void)user_data;
    GtkWidget *hbox = gtk_list_item_get_child(list_item);
    if (hbox) {
        g_object_set_data(G_OBJECT(hbox), "item", NULL);
    }
}

/* --- Асинхронный TCP-пинг --- */
typedef struct {
    AppState *st;
    ProfileItem *item;
    gint64 start_us;
} PingCtx;

static void on_ping_connected(GObject *source, GAsyncResult *res, gpointer user_data) {
    PingCtx *ctx = user_data;
    AppState *st = ctx->st;
    g_autoptr(GError) err = NULL;
    g_autoptr(GSocketConnection) conn = g_socket_client_connect_to_host_finish(G_SOCKET_CLIENT(source), res, &err);

    g_free(ctx->item->ping_text);
    if (conn) {
        gint64 ms = (g_get_monotonic_time() - ctx->start_us) / 1000;
        ctx->item->ping_text = g_strdup_printf("%" G_GINT64_FORMAT " ms", ms);
        ctx->item->ping_css = (ms < 180) ? "success" : "warning";
        g_io_stream_close(G_IO_STREAM(conn), NULL, NULL);
    } else {
        ctx->item->ping_text = g_strdup("timeout");
        ctx->item->ping_css = "error";
    }

    notify_item_updated(st, ctx->item);

    g_object_unref(ctx->item);
    g_free(ctx);
}

static void start_ping_all(AppState *st) {
    guint n = g_list_model_get_n_items(G_LIST_MODEL(st->store));
    if (n == 0) return;

    app_log(st, "Запущена проверка TCP-пинга (%u серверов)", n);

    for (guint i = 0; i < n; i++) {
        ProfileItem *item = g_list_model_get_item(G_LIST_MODEL(st->store), i);
        g_free(item->ping_text);
        item->ping_text = g_strdup("...");
        item->ping_css = "dim-label";
        notify_item_updated(st, item);

        g_autoptr(GSocketClient) client = g_socket_client_new();
        g_socket_client_set_timeout(client, 3);

        PingCtx *ctx = g_new0(PingCtx, 1);
        ctx->st = st;
        ctx->item = item;
        ctx->start_us = g_get_monotonic_time();

        g_socket_client_connect_to_host_async(client, item->profile->host, item->profile->port, NULL, on_ping_connected, ctx);
    }
}

static void on_ping_all_clicked(GtkButton *btn, AppState *st) {
    (void)btn;
    start_ping_all(st);
}

/* --- Загрузка и обновление подписок --- */
typedef struct {
    AppState *st;
    char *url;
} FetchCtx;

static void on_sub_fetched(GObject *source, GAsyncResult *res, gpointer user_data) {
    FetchCtx *fctx = user_data;
    AppState *st = fctx->st;
    g_autoptr(GError) err = NULL;

    SoupMessage *msg = soup_session_get_async_result_message(SOUP_SESSION(source), res);
    g_autoptr(GBytes) bytes = soup_session_send_and_read_finish(SOUP_SESSION(source), res, &err);

    if (err) {
        gtk_label_set_text(GTK_LABEL(st->status_label), err->message);
        app_log(st, "Ошибка загрузки подписки: %s", err->message);
        g_object_unref(source);
        g_free(fctx->url);
        g_free(fctx);
        return;
    }

    if (msg) {
        SoupMessageHeaders *hdrs = soup_message_get_response_headers(msg);
        const char *uinfo = soup_message_headers_get_one(hdrs, "Subscription-Userinfo");
        if (uinfo) {
            parse_subscription_userinfo(uinfo, &st->cfg);
        }
        const char *ptitle = soup_message_headers_get_one(hdrs, "Profile-Title");
        if (ptitle && *ptitle) {
            g_free(st->cfg.sub_title);
            if (g_str_has_prefix(ptitle, "base64:")) {
                gsize out_len = 0;
                guchar *dec = g_base64_decode(ptitle + 7, &out_len);
                st->cfg.sub_title = (dec && out_len > 0) ? g_strndup((char *)dec, out_len) : g_strdup(ptitle);
                g_free(dec);
            } else {
                st->cfg.sub_title = g_strdup(ptitle);
            }
        }
    }

    g_free(st->cfg.sub_url);
    st->cfg.sub_url = g_strdup(fctx->url);
    app_config_save(&st->cfg, st->state_path, NULL);
    update_sub_card_ui(st);

    gsize len = 0;
    const char *data = g_bytes_get_data(bytes, &len);
    g_autofree char *str = g_strndup(data, len);
    GList *parsed = parse_import_text(str);
    app_log(st, "Подписка успешно загружена (%zu байт)", len);
    add_profiles_to_ui(st, parsed, TRUE, TRUE);

    if (st->connected && st->selected) {
        start_or_switch_xray(st);
    } else {
        gtk_label_set_text(GTK_LABEL(st->status_label), "Подписка обновлена");
    }

    g_object_unref(source);
    g_free(fctx->url);
    g_free(fctx);
}

static void fetch_subscription_url(AppState *st, const char *url) {
    gtk_label_set_text(GTK_LABEL(st->status_label), "Загрузка подписки...");
    app_log(st, "Запрос подписки: %s", url);
    SoupSession *session = soup_session_new();
    soup_session_set_user_agent(session, "Raylet/0.1 (ChimeraLinux)");
    SoupMessage *msg = soup_message_new("GET", url);

    FetchCtx *fctx = g_new0(FetchCtx, 1);
    fctx->st = st;
    fctx->url = g_strdup(url);

    soup_session_send_and_read_async(session, msg, G_PRIORITY_DEFAULT, NULL, on_sub_fetched, fctx);
    g_object_unref(msg);
}

static void on_refresh_sub_clicked(GtkButton *btn, AppState *st) {
    (void)btn;
    if (st->cfg.sub_url && *st->cfg.sub_url) {
        fetch_subscription_url(st, st->cfg.sub_url);
    }
}

static void on_clipboard_read(GObject *source, GAsyncResult *res, gpointer user_data) {
    AppState *st = user_data;
    g_autoptr(GError) err = NULL;
    g_autofree char *text = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(source), res, &err);
    if (!text) return;

    g_strstrip(text);
    if (g_str_has_prefix(text, "http://") || g_str_has_prefix(text, "https://")) {
        fetch_subscription_url(st, text);
    } else {
        app_log(st, "Импорт серверов из буфера обмена");
        GList *parsed = parse_import_text(text);
        add_profiles_to_ui(st, parsed, TRUE, FALSE);
        if (!st->connected && parsed) {
            gtk_label_set_text(GTK_LABEL(st->status_label), "Серверы добавлены");
        }
    }
}

static void on_import_clicked(GtkButton *btn, AppState *st) {
    (void)btn;
    GdkClipboard *cb = gtk_widget_get_clipboard(st->window);
    gdk_clipboard_read_text_async(cb, NULL, on_clipboard_read, st);
}

static void on_clear_clicked(GtkButton *btn, AppState *st) {
    (void)btn;
    if (st->connected) stop_xray(st);
    st->selected = NULL;

    g_list_store_remove_all(st->store);
    save_profiles_to_file(NULL, st->profiles_path, NULL);

    g_clear_pointer(&st->cfg.selected_uri, g_free);
    g_clear_pointer(&st->cfg.sub_url, g_free);
    g_clear_pointer(&st->cfg.sub_title, g_free);
    st->cfg.sub_upload = st->cfg.sub_download = st->cfg.sub_total = 0;
    st->cfg.sub_expire = 0;
    app_config_save(&st->cfg, st->state_path, NULL);
    update_sub_card_ui(st);

    app_log(st, "Список серверов и подписка очищены");
    gtk_label_set_text(GTK_LABEL(st->status_label), "Список очищен");
}

/* --- Окно настроек (AdwPreferencesDialog) --- */
static void on_settings_changed(AppState *st) {
    app_config_save(&st->cfg, st->state_path, NULL);
    if (st->connected) {
        start_or_switch_xray(st);
    }
}

static void on_mode_changed(GObject *obj, GParamSpec *pspec, AppState *st) {
    (void)pspec;
    guint sel = adw_combo_row_get_selected(ADW_COMBO_ROW(obj));
    if ((ProxyMode)sel != st->cfg.mode) {
        st->cfg.mode = (ProxyMode)sel;
        app_log(st, "Изменён режим работы: %d", (int)sel);
        on_settings_changed(st);
    }
}

static void on_domain_filter_mode_changed(GObject *obj, GParamSpec *pspec, AppState *st) {
    (void)pspec;
    guint sel = adw_combo_row_get_selected(ADW_COMBO_ROW(obj));
    if ((DomainFilterMode)sel != st->cfg.domain_filter_mode) {
        st->cfg.domain_filter_mode = (DomainFilterMode)sel;
        app_log(st, "Изменён фильтр доменов: %d", (int)sel);
        on_settings_changed(st);
    }
}

static void on_custom_domains_applied(AdwEntryRow *entry, AppState *st) {
    const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
    if (g_strcmp0(st->cfg.custom_domains, text) != 0) {
        g_free(st->cfg.custom_domains);
        st->cfg.custom_domains = g_strdup(text);
        app_log(st, "Применён список доменов: %s", text);
        on_settings_changed(st);
    }
}

static void on_custom_domains_changed(GtkEditable *editable, AppState *st) {
    const char *text = gtk_editable_get_text(editable);
    g_free(st->cfg.custom_domains);
    st->cfg.custom_domains = g_strdup(text);
    app_config_save(&st->cfg, st->state_path, NULL);
}

static void on_bypass_ru_changed(GObject *obj, GParamSpec *pspec, AppState *st) {
    (void)pspec;
    st->cfg.bypass_ru = adw_switch_row_get_active(ADW_SWITCH_ROW(obj));
    app_log(st, "Обход РФ: %s", st->cfg.bypass_ru ? "вкл" : "выкл");
    on_settings_changed(st);
}

static void on_block_ads_changed(GObject *obj, GParamSpec *pspec, AppState *st) {
    (void)pspec;
    st->cfg.block_ads = adw_switch_row_get_active(ADW_SWITCH_ROW(obj));
    app_log(st, "Блокировка рекламы и трекеров: %s", st->cfg.block_ads ? "вкл" : "выкл");
    on_settings_changed(st);
}

static void on_autoconnect_changed(GObject *obj, GParamSpec *pspec, AppState *st) {
    (void)pspec;
    st->cfg.auto_connect = adw_switch_row_get_active(ADW_SWITCH_ROW(obj));
    app_config_save(&st->cfg, st->state_path, NULL);
}

/* DNS callbacks */
static void on_dns_servers_changed(GtkEditable *editable, AppState *st) {
    const char *text = gtk_editable_get_text(editable);
    g_free(st->cfg.dns_servers);
    st->cfg.dns_servers = g_strdup(text);
    app_config_save(&st->cfg, st->state_path, NULL);
}

static void on_dns_servers_applied(AdwEntryRow *entry, AppState *st) {
    const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
    g_free(st->cfg.dns_servers);
    st->cfg.dns_servers = g_strdup(text);
    app_log(st, "Обновлены DNS-серверы: %s", text);
    on_settings_changed(st);
}

static void on_fake_dns_changed(GObject *obj, GParamSpec *pspec, AppState *st) {
    (void)pspec;
    st->cfg.fake_dns = adw_switch_row_get_active(ADW_SWITCH_ROW(obj));
    app_log(st, "FakeDNS: %s", st->cfg.fake_dns ? "вкл" : "выкл");
    on_settings_changed(st);
}

/* Fragment callbacks */
static void on_fragment_enabled_changed(GObject *obj, GParamSpec *pspec, AppState *st) {
    (void)pspec;
    st->cfg.fragment_enabled = adw_switch_row_get_active(ADW_SWITCH_ROW(obj));
    app_log(st, "Фрагментация трафика: %s", st->cfg.fragment_enabled ? "вкл" : "выкл");
    on_settings_changed(st);
}

static void on_fragment_packets_changed(GtkEditable *editable, AppState *st) {
    g_free(st->cfg.fragment_packets);
    st->cfg.fragment_packets = g_strdup(gtk_editable_get_text(editable));
    app_config_save(&st->cfg, st->state_path, NULL);
}

static void on_fragment_packets_applied(AdwEntryRow *entry, AppState *st) {
    g_free(st->cfg.fragment_packets);
    st->cfg.fragment_packets = g_strdup(gtk_editable_get_text(GTK_EDITABLE(entry)));
    on_settings_changed(st);
}

static void on_fragment_length_changed(GtkEditable *editable, AppState *st) {
    g_free(st->cfg.fragment_length);
    st->cfg.fragment_length = g_strdup(gtk_editable_get_text(editable));
    app_config_save(&st->cfg, st->state_path, NULL);
}

static void on_fragment_length_applied(AdwEntryRow *entry, AppState *st) {
    g_free(st->cfg.fragment_length);
    st->cfg.fragment_length = g_strdup(gtk_editable_get_text(GTK_EDITABLE(entry)));
    on_settings_changed(st);
}

static void on_fragment_interval_changed(GtkEditable *editable, AppState *st) {
    g_free(st->cfg.fragment_interval);
    st->cfg.fragment_interval = g_strdup(gtk_editable_get_text(editable));
    app_config_save(&st->cfg, st->state_path, NULL);
}

static void on_fragment_interval_applied(AdwEntryRow *entry, AppState *st) {
    g_free(st->cfg.fragment_interval);
    st->cfg.fragment_interval = g_strdup(gtk_editable_get_text(GTK_EDITABLE(entry)));
    on_settings_changed(st);
}

/* Log level & ports */
static void on_log_level_changed(GObject *obj, GParamSpec *pspec, AppState *st) {
    (void)pspec;
    guint sel = adw_combo_row_get_selected(ADW_COMBO_ROW(obj));
    if ((XrayLogLevel)sel != st->cfg.log_level) {
        st->cfg.log_level = (XrayLogLevel)sel;
        app_log(st, "Уровень логирования ядра: %d", (int)sel);
        on_settings_changed(st);
    }
}

static void on_allow_lan_changed(GObject *obj, GParamSpec *pspec, AppState *st) {
    (void)pspec;
    st->cfg.allow_lan = adw_switch_row_get_active(ADW_SWITCH_ROW(obj));
    app_log(st, "Доступ из LAN: %s", st->cfg.allow_lan ? "вкл" : "выкл");
    on_settings_changed(st);
}

static void on_socks_port_changed(GObject *obj, GParamSpec *pspec, AppState *st) {
    (void)pspec;
    st->cfg.socks_port = (int)adw_spin_row_get_value(ADW_SPIN_ROW(obj));
    on_settings_changed(st);
}

static void on_http_port_changed(GObject *obj, GParamSpec *pspec, AppState *st) {
    (void)pspec;
    st->cfg.http_port = (int)adw_spin_row_get_value(ADW_SPIN_ROW(obj));
    on_settings_changed(st);
}

static void on_open_logs_row_activated(AdwActionRow *row, AppState *st) {
    (void)row;
    open_logs_window(st);
}

static void on_open_config_dir_activated(AdwActionRow *row, AppState *st) {
    (void)row;
    g_autoptr(GFile) dir = g_file_new_for_path(st->config_dir);
    g_autoptr(GtkFileLauncher) launcher = gtk_file_launcher_new(dir);
    gtk_file_launcher_launch(launcher, GTK_WINDOW(st->window), NULL, NULL, NULL);
    app_log(st, "Открыта папка конфигурации: %s", st->config_dir);
}

static void on_settings_clicked(GtkButton *btn, AppState *st) {
    (void)btn;
    AdwDialog *dlg = adw_preferences_dialog_new();
    adw_dialog_set_title(dlg, "Настройки");
    adw_dialog_set_content_width(dlg, 560);

    GtkWidget *page = adw_preferences_page_new();

    /* 1. Соединение и трафик */
    GtkWidget *grp_main = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(grp_main), "Соединение и трафик");

    const char *modes[] = {
        "Системный прокси",
        "Локальные порты",
        "TUN-интерфейс",
        NULL
    };
    GtkWidget *mode_row = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(mode_row), "Режим работы");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(mode_row), "DE + proxy.env, ручные порты или TUN через pkexec");
    adw_combo_row_set_model(ADW_COMBO_ROW(mode_row), G_LIST_MODEL(gtk_string_list_new(modes)));
    adw_combo_row_set_selected(ADW_COMBO_ROW(mode_row), (guint)st->cfg.mode);
    g_signal_connect(mode_row, "notify::selected", G_CALLBACK(on_mode_changed), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_main), mode_row);

    const char *domain_modes[] = {
        "Выключен",
        "Только указанные",
        "Исключить указанные",
        NULL
    };
    GtkWidget *dom_mode_row = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(dom_mode_row), "Фильтр доменов");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(dom_mode_row), "Пускать в VPN только список или обходить его");
    adw_combo_row_set_model(ADW_COMBO_ROW(dom_mode_row), G_LIST_MODEL(gtk_string_list_new(domain_modes)));
    adw_combo_row_set_selected(ADW_COMBO_ROW(dom_mode_row), (guint)st->cfg.domain_filter_mode);
    g_signal_connect(dom_mode_row, "notify::selected", G_CALLBACK(on_domain_filter_mode_changed), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_main), dom_mode_row);

    GtkWidget *dom_entry_row = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(dom_entry_row), "Домены через запятую (youtube.com, discord.com)");
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(dom_entry_row), TRUE);
    if (st->cfg.custom_domains) {
        gtk_editable_set_text(GTK_EDITABLE(dom_entry_row), st->cfg.custom_domains);
    }
    g_signal_connect(dom_entry_row, "changed", G_CALLBACK(on_custom_domains_changed), st);
    g_signal_connect(dom_entry_row, "apply", G_CALLBACK(on_custom_domains_applied), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_main), dom_entry_row);

    GtkWidget *ru_row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ru_row), "Обход РФ и локальных сетей");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(ru_row), "geoip:ru и .ru/.рф напрямую без VPN");
    adw_switch_row_set_active(ADW_SWITCH_ROW(ru_row), st->cfg.bypass_ru);
    g_signal_connect(ru_row, "notify::active", G_CALLBACK(on_bypass_ru_changed), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_main), ru_row);

    GtkWidget *ads_row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ads_row), "Блокировка рекламы и трекеров");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(ads_row), "Блокировать geosite:category-ads-all через blackhole");
    adw_switch_row_set_active(ADW_SWITCH_ROW(ads_row), st->cfg.block_ads);
    g_signal_connect(ads_row, "notify::active", G_CALLBACK(on_block_ads_changed), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_main), ads_row);

    GtkWidget *auto_row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(auto_row), "Подключаться при запуске");
    adw_switch_row_set_active(ADW_SWITCH_ROW(auto_row), st->cfg.auto_connect);
    g_signal_connect(auto_row, "notify::active", G_CALLBACK(on_autoconnect_changed), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_main), auto_row);

    /* 2. DNS и обход DPI */
    GtkWidget *grp_dns = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(grp_dns), "DNS и обход DPI");

    GtkWidget *dns_entry = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(dns_entry), "Кастомные DNS (1.1.1.1, https://8.8.8.8/dns-query)");
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(dns_entry), TRUE);
    if (st->cfg.dns_servers) {
        gtk_editable_set_text(GTK_EDITABLE(dns_entry), st->cfg.dns_servers);
    }
    g_signal_connect(dns_entry, "changed", G_CALLBACK(on_dns_servers_changed), st);
    g_signal_connect(dns_entry, "apply", G_CALLBACK(on_dns_servers_applied), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_dns), dns_entry);

    GtkWidget *fakedns_row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(fakedns_row), "FakeDNS");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(fakedns_row), "Ускоряет резолвинг и предотвращает утечки DNS в TUN");
    adw_switch_row_set_active(ADW_SWITCH_ROW(fakedns_row), st->cfg.fake_dns);
    g_signal_connect(fakedns_row, "notify::active", G_CALLBACK(on_fake_dns_changed), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_dns), fakedns_row);

    GtkWidget *frag_row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(frag_row), "Фрагментация TLS/TCP");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(frag_row), "Дробление ClientHello для обхода DPI (sockopt.dialerProxy)");
    adw_switch_row_set_active(ADW_SWITCH_ROW(frag_row), st->cfg.fragment_enabled);
    g_signal_connect(frag_row, "notify::active", G_CALLBACK(on_fragment_enabled_changed), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_dns), frag_row);

    GtkWidget *frag_pkt_row = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(frag_pkt_row), "Пакеты фрагментации (tlshello или 1-3)");
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(frag_pkt_row), TRUE);
    if (st->cfg.fragment_packets) {
        gtk_editable_set_text(GTK_EDITABLE(frag_pkt_row), st->cfg.fragment_packets);
    }
    g_signal_connect(frag_pkt_row, "changed", G_CALLBACK(on_fragment_packets_changed), st);
    g_signal_connect(frag_pkt_row, "apply", G_CALLBACK(on_fragment_packets_applied), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_dns), frag_pkt_row);

    GtkWidget *frag_len_row = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(frag_len_row), "Длина фрагмента в байтах (например, 100-200)");
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(frag_len_row), TRUE);
    if (st->cfg.fragment_length) {
        gtk_editable_set_text(GTK_EDITABLE(frag_len_row), st->cfg.fragment_length);
    }
    g_signal_connect(frag_len_row, "changed", G_CALLBACK(on_fragment_length_changed), st);
    g_signal_connect(frag_len_row, "apply", G_CALLBACK(on_fragment_length_applied), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_dns), frag_len_row);

    GtkWidget *frag_int_row = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(frag_int_row), "Интервал между фрагментами в мс (например, 10-20)");
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(frag_int_row), TRUE);
    if (st->cfg.fragment_interval) {
        gtk_editable_set_text(GTK_EDITABLE(frag_int_row), st->cfg.fragment_interval);
    }
    g_signal_connect(frag_int_row, "changed", G_CALLBACK(on_fragment_interval_changed), st);
    g_signal_connect(frag_int_row, "apply", G_CALLBACK(on_fragment_interval_applied), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_dns), frag_int_row);

    /* 3. Локальные порты */
    GtkWidget *grp_net = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(grp_net), "Локальные порты");

    GtkWidget *socks_row = adw_spin_row_new_with_range(1024, 65535, 1);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(socks_row), "SOCKS5 порт");
    adw_spin_row_set_value(ADW_SPIN_ROW(socks_row), st->cfg.socks_port);
    g_signal_connect(socks_row, "notify::value", G_CALLBACK(on_socks_port_changed), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_net), socks_row);

    GtkWidget *http_row = adw_spin_row_new_with_range(1024, 65535, 1);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(http_row), "HTTP порт");
    adw_spin_row_set_value(ADW_SPIN_ROW(http_row), st->cfg.http_port);
    g_signal_connect(http_row, "notify::value", G_CALLBACK(on_http_port_changed), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_net), http_row);

    GtkWidget *lan_row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(lan_row), "Доступ из локальной сети");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(lan_row), "Слушать 0.0.0.0 вместо 127.0.0.1");
    adw_switch_row_set_active(ADW_SWITCH_ROW(lan_row), st->cfg.allow_lan);
    g_signal_connect(lan_row, "notify::active", G_CALLBACK(on_allow_lan_changed), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_net), lan_row);

    /* 4. Диагностика и логи */
    GtkWidget *grp_diag = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(grp_diag), "Диагностика и логи");

    const char *log_levels[] = {
        "Отключено (none)",
        "Только ошибки (error)",
        "Предупреждения (warning)",
        "Информация (info)",
        "Отладка (debug)",
        NULL
    };
    GtkWidget *log_lvl_row = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(log_lvl_row), "Уровень логирования Xray");
    adw_combo_row_set_model(ADW_COMBO_ROW(log_lvl_row), G_LIST_MODEL(gtk_string_list_new(log_levels)));
    adw_combo_row_set_selected(ADW_COMBO_ROW(log_lvl_row), (guint)st->cfg.log_level);
    g_signal_connect(log_lvl_row, "notify::selected", G_CALLBACK(on_log_level_changed), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_diag), log_lvl_row);

    GtkWidget *logs_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(logs_row), "Логи");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(logs_row), "Открыть отдельное окно с журналом клиента и Xray");
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(logs_row), TRUE);
    adw_action_row_add_suffix(ADW_ACTION_ROW(logs_row), gtk_image_new_from_icon_name("go-next-symbolic"));
    g_signal_connect(logs_row, "activated", G_CALLBACK(on_open_logs_row_activated), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_diag), logs_row);

    GtkWidget *cfg_dir_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(cfg_dir_row), "Открыть папку конфигурации");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(cfg_dir_row), st->config_dir);
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(cfg_dir_row), TRUE);
    adw_action_row_add_suffix(ADW_ACTION_ROW(cfg_dir_row), gtk_image_new_from_icon_name("folder-open-symbolic"));
    g_signal_connect(cfg_dir_row, "activated", G_CALLBACK(on_open_config_dir_activated), st);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(grp_diag), cfg_dir_row);

    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(grp_main));
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(grp_dns));
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(grp_net));
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(grp_diag));
    adw_preferences_dialog_add(ADW_PREFERENCES_DIALOG(dlg), ADW_PREFERENCES_PAGE(page));

    adw_dialog_present(dlg, st->window);
}

static void on_selection_changed(GtkSingleSelection *sel, GParamSpec *pspec, AppState *st) {
    (void)pspec;
    ProfileItem *item = gtk_single_selection_get_selected_item(sel);
    if (!item || !item->profile || item->profile == st->selected) return;

    st->selected = item->profile;

    if (g_strcmp0(st->cfg.selected_uri, st->selected->raw_uri) != 0) {
        g_free(st->cfg.selected_uri);
        st->cfg.selected_uri = g_strdup(st->selected->raw_uri);
        app_config_save(&st->cfg, st->state_path, NULL);
    }

    if (st->connected) {
        start_or_switch_xray(st);
    }
}

static void on_power_clicked(GtkButton *btn, AppState *st) {
    (void)btn;
    if (st->connected) {
        stop_xray(st);
        return;
    }
    start_or_switch_xray(st);
}

/* --- Сохранение размера окна строго при закрытии / максимизации --- */
static void save_window_geometry(AppState *st) {
    if (!st->window) return;
    GtkWindow *win = GTK_WINDOW(st->window);

    gboolean maximized = gtk_window_is_maximized(win);
    gboolean fullscreen = gtk_window_is_fullscreen(win);
    st->cfg.win_maximized = maximized;
    st->cfg.win_fullscreen = fullscreen;

    if (!maximized && !fullscreen) {
        int w = 0, h = 0;
        gtk_window_get_default_size(win, &w, &h);
        if (w <= 0) w = gtk_widget_get_width(st->window);
        if (h <= 0) h = gtk_widget_get_height(st->window);
        if (w >= 320) st->cfg.win_width = w;
        if (h >= 400) st->cfg.win_height = h;
    }

    app_config_save(&st->cfg, st->state_path, NULL);
}

static void on_window_max_fs_notify(GObject *obj, GParamSpec *pspec, AppState *st) {
    (void)obj;
    (void)pspec;
    save_window_geometry(st);
}

static gboolean on_window_close_request(GtkWindow *win, AppState *st) {
    (void)win;
    save_window_geometry(st);
    return FALSE;
}

static void on_activate(GtkApplication *app, AppState *st) {
    apply_app_css();

    st->window = adw_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(st->window), "Raylet");
    gtk_window_set_default_size(GTK_WINDOW(st->window), st->cfg.win_width, st->cfg.win_height);

    if (st->cfg.win_maximized) {
        gtk_window_maximize(GTK_WINDOW(st->window));
    }
    if (st->cfg.win_fullscreen) {
        gtk_window_fullscreen(GTK_WINDOW(st->window));
    }

    g_signal_connect(st->window, "notify::maximized", G_CALLBACK(on_window_max_fs_notify), st);
    g_signal_connect(st->window, "notify::fullscreened", G_CALLBACK(on_window_max_fs_notify), st);
    g_signal_connect(st->window, "close-request", G_CALLBACK(on_window_close_request), st);

    GtkWidget *toolbar_view = adw_toolbar_view_new();
    GtkWidget *header = adw_header_bar_new();

    GtkWidget *settings_btn = gtk_button_new_from_icon_name("emblem-system-symbolic");
    gtk_widget_set_tooltip_text(settings_btn, "Настройки");
    g_signal_connect(settings_btn, "clicked", G_CALLBACK(on_settings_clicked), st);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), settings_btn);

    GtkWidget *clear_btn = gtk_button_new_from_icon_name("user-trash-symbolic");
    gtk_widget_set_tooltip_text(clear_btn, "Очистить список");
    g_signal_connect(clear_btn, "clicked", G_CALLBACK(on_clear_clicked), st);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), clear_btn);

    GtkWidget *ping_btn = gtk_button_new_from_icon_name("network-wireless-signal-excellent-symbolic");
    gtk_widget_set_tooltip_text(ping_btn, "Проверить пинг серверов");
    g_signal_connect(ping_btn, "clicked", G_CALLBACK(on_ping_all_clicked), st);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), ping_btn);

    st->refresh_btn = gtk_button_new_from_icon_name("view-refresh-symbolic");
    gtk_widget_set_tooltip_text(st->refresh_btn, "Обновить подписку");
    g_signal_connect(st->refresh_btn, "clicked", G_CALLBACK(on_refresh_sub_clicked), st);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), st->refresh_btn);

    GtkWidget *import_btn = gtk_button_new_from_icon_name("edit-paste-symbolic");
    gtk_widget_set_tooltip_text(import_btn, "Импорт из буфера (ссылка или подписка)");
    g_signal_connect(import_btn, "clicked", G_CALLBACK(on_import_clicked), st);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), import_btn);

    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar_view), header);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_margin_top(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);

    st->power_btn = gtk_button_new_with_label("Подключить");
    gtk_widget_add_css_class(st->power_btn, "pill");
    gtk_widget_add_css_class(st->power_btn, "suggested-action");
    gtk_widget_set_size_request(st->power_btn, -1, 48);
    g_signal_connect(st->power_btn, "clicked", G_CALLBACK(on_power_clicked), st);

    st->status_label = gtk_label_new("Отключено");
    gtk_label_set_single_line_mode(GTK_LABEL(st->status_label), TRUE);
    gtk_widget_add_css_class(st->status_label, "dim-label");

    st->sub_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_add_css_class(st->sub_card, "card");
    gtk_widget_set_margin_top(st->sub_card, 2);
    gtk_widget_set_margin_bottom(st->sub_card, 2);

    GtkWidget *sub_inner = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(sub_inner, 10);
    gtk_widget_set_margin_bottom(sub_inner, 10);
    gtk_widget_set_margin_start(sub_inner, 12);
    gtk_widget_set_margin_end(sub_inner, 12);

    st->sub_title_label = gtk_label_new("Подписка");
    gtk_widget_set_halign(st->sub_title_label, GTK_ALIGN_START);
    gtk_label_set_single_line_mode(GTK_LABEL(st->sub_title_label), TRUE);
    gtk_widget_add_css_class(st->sub_title_label, "heading");

    st->sub_info_label = gtk_label_new("");
    gtk_widget_set_halign(st->sub_info_label, GTK_ALIGN_START);
    gtk_label_set_single_line_mode(GTK_LABEL(st->sub_info_label), TRUE);
    gtk_widget_add_css_class(st->sub_info_label, "caption");
    gtk_widget_add_css_class(st->sub_info_label, "dim-label");

    st->sub_progress = gtk_progress_bar_new();

    gtk_box_append(GTK_BOX(sub_inner), st->sub_title_label);
    gtk_box_append(GTK_BOX(sub_inner), st->sub_info_label);
    gtk_box_append(GTK_BOX(sub_inner), st->sub_progress);
    gtk_box_append(GTK_BOX(st->sub_card), sub_inner);

    /* Виртуализированный список серверов */
    st->store = g_list_store_new(RAYLET_TYPE_PROFILE_ITEM);
    st->selection = gtk_single_selection_new(G_LIST_MODEL(st->store));
    gtk_single_selection_set_autoselect(st->selection, FALSE);
    g_signal_connect(st->selection, "notify::selected", G_CALLBACK(on_selection_changed), st);

    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "setup", G_CALLBACK(on_list_item_setup), st);
    g_signal_connect(factory, "bind", G_CALLBACK(on_list_item_bind), NULL);
    g_signal_connect(factory, "unbind", G_CALLBACK(on_list_item_unbind), NULL);

    st->list_view = gtk_list_view_new(GTK_SELECTION_MODEL(st->selection), factory);
    gtk_list_view_set_show_separators(GTK_LIST_VIEW(st->list_view), TRUE);
    gtk_widget_add_css_class(st->list_view, "card");
    gtk_widget_add_css_class(st->list_view, "raylet-list");
    gtk_widget_set_overflow(st->list_view, GTK_OVERFLOW_HIDDEN);
    gtk_widget_set_valign(st->list_view, GTK_ALIGN_START);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), st->list_view);

    gtk_box_append(GTK_BOX(box), st->power_btn);
    gtk_box_append(GTK_BOX(box), st->status_label);
    gtk_box_append(GTK_BOX(box), st->sub_card);
    gtk_box_append(GTK_BOX(box), scroll);

    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar_view), box);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(st->window), toolbar_view);

    update_sub_card_ui(st);
    GList *saved = load_profiles_from_file(st->profiles_path);
    if (saved) {
        add_profiles_to_ui(st, saved, FALSE, FALSE);
    }

    gtk_window_present(GTK_WINDOW(st->window));

    if (st->cfg.auto_connect && st->selected) {
        start_or_switch_xray(st);
    }
}

int main(int argc, char **argv) {
    AppState st = {0};
    st.log_buf = g_string_new("");
    st.config_dir = g_build_filename(g_get_user_config_dir(), "raylet", NULL);
    g_mkdir_with_parents(st.config_dir, 0700);
    st.runtime_cfg_path = g_build_filename(st.config_dir, "active_config.json", NULL);
    st.profiles_path = g_build_filename(st.config_dir, "profiles.txt", NULL);
    st.state_path = g_build_filename(st.config_dir, "state.ini", NULL);
    st.env_path = g_build_filename(st.config_dir, "proxy.env", NULL);

    app_log(&st, "Raylet запущен (конфигурация: %s)", st.config_dir);
    app_config_load(&st.cfg, st.state_path);

    g_autoptr(AdwApplication) app = adw_application_new("org.raylet.app", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), &st);
    int status = g_application_run(G_APPLICATION(app), argc, argv);

    stop_xray(&st);
    if (st.log_window) {
        gtk_window_destroy(GTK_WINDOW(st.log_window));
    }
    g_clear_object(&st.selection);
    g_clear_object(&st.store);
    app_config_clear(&st.cfg);
    g_string_free(st.log_buf, TRUE);
    g_free(st.config_dir);
    g_free(st.runtime_cfg_path);
    g_free(st.profiles_path);
    g_free(st.state_path);
    g_free(st.env_path);
    return status;
}
