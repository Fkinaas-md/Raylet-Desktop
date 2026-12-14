#include "parser.h"
#include <json-glib/json-glib.h>
#include <string.h>
#include <stdlib.h>

void app_config_init_defaults(AppConfig *cfg) {
    memset(cfg, 0, sizeof(AppConfig));
    cfg->mode = PROXY_MODE_SYSTEM;
    cfg->socks_port = 10808;
    cfg->http_port = 10809;
    cfg->allow_lan = FALSE;
    cfg->bypass_ru = TRUE;
    cfg->block_ads = FALSE;
    cfg->auto_connect = FALSE;
    cfg->domain_filter_mode = DOMAIN_FILTER_OFF;

    cfg->dns_servers = g_strdup("");
    cfg->fake_dns = FALSE;

    cfg->fragment_enabled = FALSE;
    cfg->fragment_packets = g_strdup("tlshello");
    cfg->fragment_length = g_strdup("100-200");
    cfg->fragment_interval = g_strdup("10-20");

    cfg->log_level = XRAY_LOG_WARNING;

    cfg->win_width = 480;
    cfg->win_height = 680;
    cfg->win_maximized = FALSE;
    cfg->win_fullscreen = FALSE;
}

void app_config_clear(AppConfig *cfg) {
    if (!cfg) return;
    g_free(cfg->custom_domains);
    g_free(cfg->selected_uri);
    g_free(cfg->dns_servers);
    g_free(cfg->fragment_packets);
    g_free(cfg->fragment_length);
    g_free(cfg->fragment_interval);
    g_free(cfg->sub_url);
    g_free(cfg->sub_title);
    memset(cfg, 0, sizeof(AppConfig));
}

void app_config_load(AppConfig *cfg, const char *filepath) {
    app_config_init_defaults(cfg);
    g_autoptr(GKeyFile) kf = g_key_file_new();
    if (!g_key_file_load_from_file(kf, filepath, G_KEY_FILE_NONE, NULL)) {
        return;
    }

    if (g_key_file_has_key(kf, "General", "mode", NULL))
        cfg->mode = (ProxyMode)g_key_file_get_integer(kf, "General", "mode", NULL);
    if (g_key_file_has_key(kf, "General", "socks_port", NULL))
        cfg->socks_port = g_key_file_get_integer(kf, "General", "socks_port", NULL);
    if (g_key_file_has_key(kf, "General", "http_port", NULL))
        cfg->http_port = g_key_file_get_integer(kf, "General", "http_port", NULL);
    if (g_key_file_has_key(kf, "General", "allow_lan", NULL))
        cfg->allow_lan = g_key_file_get_boolean(kf, "General", "allow_lan", NULL);
    if (g_key_file_has_key(kf, "General", "bypass_ru", NULL))
        cfg->bypass_ru = g_key_file_get_boolean(kf, "General", "bypass_ru", NULL);
    if (g_key_file_has_key(kf, "General", "block_ads", NULL))
        cfg->block_ads = g_key_file_get_boolean(kf, "General", "block_ads", NULL);
    if (g_key_file_has_key(kf, "General", "auto_connect", NULL))
        cfg->auto_connect = g_key_file_get_boolean(kf, "General", "auto_connect", NULL);
    if (g_key_file_has_key(kf, "General", "domain_filter_mode", NULL))
        cfg->domain_filter_mode = (DomainFilterMode)g_key_file_get_integer(kf, "General", "domain_filter_mode", NULL);
    if (g_key_file_has_key(kf, "General", "log_level", NULL))
        cfg->log_level = (XrayLogLevel)g_key_file_get_integer(kf, "General", "log_level", NULL);

    cfg->custom_domains = g_key_file_get_string(kf, "General", "custom_domains", NULL);
    cfg->selected_uri = g_key_file_get_string(kf, "General", "selected_uri", NULL);

    /* DNS */
    if (g_key_file_has_key(kf, "DNS", "servers", NULL)) {
        g_free(cfg->dns_servers);
        cfg->dns_servers = g_key_file_get_string(kf, "DNS", "servers", NULL);
    }
    if (g_key_file_has_key(kf, "DNS", "fake_dns", NULL)) {
        cfg->fake_dns = g_key_file_get_boolean(kf, "DNS", "fake_dns", NULL);
    }

    /* Fragment */
    if (g_key_file_has_key(kf, "Fragment", "enabled", NULL)) {
        cfg->fragment_enabled = g_key_file_get_boolean(kf, "Fragment", "enabled", NULL);
    }
    if (g_key_file_has_key(kf, "Fragment", "packets", NULL)) {
        g_free(cfg->fragment_packets);
        cfg->fragment_packets = g_key_file_get_string(kf, "Fragment", "packets", NULL);
    }
    if (g_key_file_has_key(kf, "Fragment", "length", NULL)) {
        g_free(cfg->fragment_length);
        cfg->fragment_length = g_key_file_get_string(kf, "Fragment", "length", NULL);
    }
    if (g_key_file_has_key(kf, "Fragment", "interval", NULL)) {
        g_free(cfg->fragment_interval);
        cfg->fragment_interval = g_key_file_get_string(kf, "Fragment", "interval", NULL);
    }

    /* Window */
    if (g_key_file_has_key(kf, "Window", "width", NULL)) {
        int w = g_key_file_get_integer(kf, "Window", "width", NULL);
        if (w >= 320) cfg->win_width = w;
    }
    if (g_key_file_has_key(kf, "Window", "height", NULL)) {
        int h = g_key_file_get_integer(kf, "Window", "height", NULL);
        if (h >= 400) cfg->win_height = h;
    }
    if (g_key_file_has_key(kf, "Window", "maximized", NULL)) {
        cfg->win_maximized = g_key_file_get_boolean(kf, "Window", "maximized", NULL);
    }
    if (g_key_file_has_key(kf, "Window", "fullscreen", NULL)) {
        cfg->win_fullscreen = g_key_file_get_boolean(kf, "Window", "fullscreen", NULL);
    }

    /* Subscription */
    cfg->sub_url = g_key_file_get_string(kf, "Subscription", "url", NULL);
    cfg->sub_title = g_key_file_get_string(kf, "Subscription", "title", NULL);
    cfg->sub_upload = g_key_file_get_uint64(kf, "Subscription", "upload", NULL);
    cfg->sub_download = g_key_file_get_uint64(kf, "Subscription", "download", NULL);
    cfg->sub_total = g_key_file_get_uint64(kf, "Subscription", "total", NULL);
    cfg->sub_expire = g_key_file_get_int64(kf, "Subscription", "expire", NULL);
}

gboolean app_config_save(const AppConfig *cfg, const char *filepath, GError **error) {
    g_autoptr(GKeyFile) kf = g_key_file_new();
    g_key_file_set_integer(kf, "General", "mode", (int)cfg->mode);
    g_key_file_set_integer(kf, "General", "socks_port", cfg->socks_port);
    g_key_file_set_integer(kf, "General", "http_port", cfg->http_port);
    g_key_file_set_boolean(kf, "General", "allow_lan", cfg->allow_lan);
    g_key_file_set_boolean(kf, "General", "bypass_ru", cfg->bypass_ru);
    g_key_file_set_boolean(kf, "General", "block_ads", cfg->block_ads);
    g_key_file_set_boolean(kf, "General", "auto_connect", cfg->auto_connect);
    g_key_file_set_integer(kf, "General", "domain_filter_mode", (int)cfg->domain_filter_mode);
    g_key_file_set_integer(kf, "General", "log_level", (int)cfg->log_level);

    if (cfg->custom_domains) g_key_file_set_string(kf, "General", "custom_domains", cfg->custom_domains);
    if (cfg->selected_uri) g_key_file_set_string(kf, "General", "selected_uri", cfg->selected_uri);

    if (cfg->dns_servers) g_key_file_set_string(kf, "DNS", "servers", cfg->dns_servers);
    g_key_file_set_boolean(kf, "DNS", "fake_dns", cfg->fake_dns);

    g_key_file_set_boolean(kf, "Fragment", "enabled", cfg->fragment_enabled);
    if (cfg->fragment_packets) g_key_file_set_string(kf, "Fragment", "packets", cfg->fragment_packets);
    if (cfg->fragment_length) g_key_file_set_string(kf, "Fragment", "length", cfg->fragment_length);
    if (cfg->fragment_interval) g_key_file_set_string(kf, "Fragment", "interval", cfg->fragment_interval);

    g_key_file_set_integer(kf, "Window", "width", cfg->win_width);
    g_key_file_set_integer(kf, "Window", "height", cfg->win_height);
    g_key_file_set_boolean(kf, "Window", "maximized", cfg->win_maximized);
    g_key_file_set_boolean(kf, "Window", "fullscreen", cfg->win_fullscreen);

    if (cfg->sub_url) g_key_file_set_string(kf, "Subscription", "url", cfg->sub_url);
    if (cfg->sub_title) g_key_file_set_string(kf, "Subscription", "title", cfg->sub_title);
    g_key_file_set_uint64(kf, "Subscription", "upload", cfg->sub_upload);
    g_key_file_set_uint64(kf, "Subscription", "download", cfg->sub_download);
    g_key_file_set_uint64(kf, "Subscription", "total", cfg->sub_total);
    g_key_file_set_int64(kf, "Subscription", "expire", cfg->sub_expire);

    return g_key_file_save_to_file(kf, filepath, error);
}

void parse_subscription_userinfo(const char *header, AppConfig *cfg) {
    if (!header || !cfg) return;
    cfg->sub_upload = 0;
    cfg->sub_download = 0;
    cfg->sub_total = 0;
    cfg->sub_expire = 0;

    g_auto(GStrv) parts = g_strsplit(header, ";", -1);
    for (int i = 0; parts[i] != NULL; i++) {
        char *kv = g_strstrip(parts[i]);
        char *eq = strchr(kv, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = g_strstrip(kv);
        const char *v = g_strstrip(eq + 1);

        if (g_strcmp0(k, "upload") == 0) cfg->sub_upload = g_ascii_strtoull(v, NULL, 10);
        else if (g_strcmp0(k, "download") == 0) cfg->sub_download = g_ascii_strtoull(v, NULL, 10);
        else if (g_strcmp0(k, "total") == 0) cfg->sub_total = g_ascii_strtoull(v, NULL, 10);
        else if (g_strcmp0(k, "expire") == 0) cfg->sub_expire = g_ascii_strtoll(v, NULL, 10);
    }
}

void proxy_profile_free(ProxyProfile *p) {
    if (!p) return;
    g_free(p->name);
    g_free(p->raw_uri);
    g_free(p->host);
    g_free(p->protocol_info);
    g_free(p);
}

static char *get_query_param(GHashTable *params, const char *key, const char *def) {
    if (!params) return g_strdup(def);
    const char *val = g_hash_table_lookup(params, key);
    if (!val) return g_strdup(def);
    char *unescaped = g_uri_unescape_string(val, NULL);
    return unescaped ? unescaped : g_strdup(val);
}

static char *build_protocol_summary(GUri *uri) {
    const char *scheme = g_uri_get_scheme(uri);
    g_autofree char *scheme_up = g_ascii_strup(scheme ? scheme : "proxy", -1);

    g_autoptr(GHashTable) params = g_uri_parse_params(
        g_uri_get_query(uri) ? g_uri_get_query(uri) : "",
        -1, "&", G_URI_PARAMS_NONE, NULL);

    g_autofree char *type = get_query_param(params, "type", "tcp");
    g_autofree char *sec = get_query_param(params, "security", "none");
    g_autofree char *type_up = g_ascii_strup(type, -1);
    g_autofree char *sec_up = g_ascii_strup(sec, -1);

    if (g_strcmp0(sec, "none") != 0 && *sec) {
        return g_strdup_printf("%s • %s • %s", scheme_up, sec_up, type_up);
    }
    return g_strdup_printf("%s • %s", scheme_up, type_up);
}

ProxyProfile *parse_single_uri(const char *raw_line) {
    if (!raw_line || !*raw_line) return NULL;
    g_autofree char *line = g_strstrip(g_strdup(raw_line));
    if (!g_str_has_prefix(line, "vless://") && !g_str_has_prefix(line, "trojan://")) {
        return NULL;
    }

    g_autoptr(GUri) uri = g_uri_parse(line, G_URI_FLAGS_PARSE_RELAXED, NULL);
    if (!uri) return NULL;

    const char *host = g_uri_get_host(uri);
    if (!host || !*host) return NULL;

    ProxyProfile *p = g_new0(ProxyProfile, 1);
    const char *frag = g_uri_get_fragment(uri);
    p->name = (frag && *frag) ? g_uri_unescape_string(frag, NULL) : g_strdup(host);
    if (!p->name || !*p->name) {
        g_free(p->name);
        p->name = g_strdup(host);
    }
    p->raw_uri = g_strdup(line);
    p->host = g_strdup(host);
    p->port = g_uri_get_port(uri) > 0 ? g_uri_get_port(uri) : 443;
    p->protocol_info = build_protocol_summary(uri);
    return p;
}

GList *parse_import_text(const char *text) {
    GList *list = NULL;
    if (!text || !*text) return NULL;

    g_autofree char *trimmed = g_strstrip(g_strdup(text));
    g_autofree char *decoded = NULL;

    if (!g_str_has_prefix(trimmed, "vless://") &&
        !g_str_has_prefix(trimmed, "trojan://") &&
        !g_str_has_prefix(trimmed, "vmess://") &&
        !g_str_has_prefix(trimmed, "ss://")) {
        gsize out_len = 0;
        guchar *raw = g_base64_decode(trimmed, &out_len);
        if (raw && out_len > 0) {
            decoded = g_strndup((char *)raw, out_len);
            g_free(raw);
            trimmed = g_steal_pointer(&decoded);
        }
    }

    g_auto(GStrv) lines = g_strsplit_set(trimmed, "\r\n", -1);
    for (int i = 0; lines[i] != NULL; i++) {
        ProxyProfile *p = parse_single_uri(lines[i]);
        if (p) {
            list = g_list_append(list, p);
        }
    }
    return list;
}

gboolean save_profiles_to_file(GList *profiles, const char *filepath, GError **error) {
    g_autoptr(GString) buf = g_string_new("");
    for (GList *l = profiles; l != NULL; l = l->next) {
        ProxyProfile *p = l->data;
        if (p && p->raw_uri) {
            g_string_append(buf, p->raw_uri);
            g_string_append_c(buf, '\n');
        }
    }
    return g_file_set_contents(filepath, buf->str, buf->len, error);
}

GList *load_profiles_from_file(const char *filepath) {
    g_autofree char *contents = NULL;
    if (!g_file_get_contents(filepath, &contents, NULL, NULL)) {
        return NULL;
    }
    return parse_import_text(contents);
}

static void add_sniffing_obj(JsonBuilder *b, gboolean fake_dns) {
    json_builder_set_member_name(b, "sniffing");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "enabled"); json_builder_add_boolean_value(b, TRUE);
    json_builder_set_member_name(b, "destOverride");
    json_builder_begin_array(b);
    json_builder_add_string_value(b, "http");
    json_builder_add_string_value(b, "tls");
    json_builder_add_string_value(b, "quic");
    if (fake_dns) {
        json_builder_add_string_value(b, "fakedns");
    }
    json_builder_end_array(b);
    json_builder_end_object(b);
}

static GPtrArray *parse_csv_list(const char *csv, gboolean strip_proto) {
    GPtrArray *arr = g_ptr_array_new_with_free_func(g_free);
    if (!csv || !*csv) return arr;

    g_auto(GStrv) parts = g_strsplit(csv, ",", -1);
    for (int i = 0; parts[i] != NULL; i++) {
        char *d = g_strstrip(parts[i]);
        if (!*d) continue;
        if (strip_proto) {
            if (g_str_has_prefix(d, "http://")) d += 7;
            else if (g_str_has_prefix(d, "https://")) d += 8;
            char *slash = strchr(d, '/');
            if (slash) *slash = '\0';
            g_strstrip(d);
        }
        if (*d) {
            g_ptr_array_add(arr, g_strdup(d));
        }
    }
    return arr;
}

static const char *log_level_to_str(XrayLogLevel lvl) {
    switch (lvl) {
        case XRAY_LOG_NONE:    return "none";
        case XRAY_LOG_ERROR:   return "error";
        case XRAY_LOG_WARNING: return "warning";
        case XRAY_LOG_DEBUG:   return "debug";
        case XRAY_LOG_INFO:
        default:               return "info";
    }
}

char *generate_xray_config_string(const ProxyProfile *profile, const AppConfig *cfg, GError **error) {
    g_autoptr(GUri) uri = g_uri_parse(profile->raw_uri, G_URI_FLAGS_PARSE_RELAXED, error);
    if (!uri) return NULL;

    const char *scheme = g_uri_get_scheme(uri);
    const char *uuid = g_uri_get_user(uri);
    const char *host = g_uri_get_host(uri);
    int port = g_uri_get_port(uri);
    if (port <= 0) port = 443;

    g_autoptr(GHashTable) params = g_uri_parse_params(
        g_uri_get_query(uri) ? g_uri_get_query(uri) : "",
        -1, "&", G_URI_PARAMS_NONE, NULL);

    g_autofree char *security = get_query_param(params, "security", "none");
    g_autofree char *type = get_query_param(params, "type", "tcp");
    g_autofree char *sni = get_query_param(params, "sni", host);
    g_autofree char *fp = get_query_param(params, "fp", "chrome");
    g_autofree char *pbk = get_query_param(params, "pbk", "");
    g_autofree char *sid = get_query_param(params, "sid", "");
    g_autofree char *flow = get_query_param(params, "flow", "");
    g_autofree char *path = get_query_param(params, "path", "/");
    g_autofree char *net_host = get_query_param(params, "host", host);
    g_autofree char *service_name = get_query_param(params, "serviceName", "");
    g_autofree char *mode = get_query_param(params, "mode", "auto");

    const char *listen_addr = cfg->allow_lan ? "0.0.0.0" : "127.0.0.1";

    g_autoptr(JsonBuilder) b = json_builder_new();
    json_builder_begin_object(b);

    // 1. Log
    json_builder_set_member_name(b, "log");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "loglevel");
    json_builder_add_string_value(b, log_level_to_str(cfg->log_level));
    json_builder_end_object(b);

    // 2. DNS
    g_autoptr(GPtrArray) dns_list = parse_csv_list(cfg->dns_servers, FALSE);
    if (dns_list->len > 0 || cfg->fake_dns) {
        json_builder_set_member_name(b, "dns");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "servers");
        json_builder_begin_array(b);
        if (cfg->fake_dns) {
            json_builder_add_string_value(b, "fakedns");
        }
        for (guint i = 0; i < dns_list->len; i++) {
            json_builder_add_string_value(b, g_ptr_array_index(dns_list, i));
        }
        if (dns_list->len == 0) {
            json_builder_add_string_value(b, "1.1.1.1");
        }
        json_builder_end_array(b);
        json_builder_end_object(b);
    }

    // 3. Inbounds
    json_builder_set_member_name(b, "inbounds");
    json_builder_begin_array(b);

    const char *protos[] = {"socks", "http"};
    int ports[] = {cfg->socks_port, cfg->http_port};
    for (int i = 0; i < 2; i++) {
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "tag"); json_builder_add_string_value(b, protos[i]);
        json_builder_set_member_name(b, "listen"); json_builder_add_string_value(b, listen_addr);
        json_builder_set_member_name(b, "port"); json_builder_add_int_value(b, ports[i]);
        json_builder_set_member_name(b, "protocol"); json_builder_add_string_value(b, protos[i]);
        add_sniffing_obj(b, cfg->fake_dns);
        json_builder_end_object(b);
    }

    if (cfg->mode == PROXY_MODE_TUN) {
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "tag"); json_builder_add_string_value(b, "tun-in");
        json_builder_set_member_name(b, "port"); json_builder_add_int_value(b, 0);
        json_builder_set_member_name(b, "protocol"); json_builder_add_string_value(b, "tun");
        json_builder_set_member_name(b, "settings");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "name"); json_builder_add_string_value(b, "xray0");
        json_builder_set_member_name(b, "MTU"); json_builder_add_int_value(b, 1500);
        json_builder_end_object(b);
        add_sniffing_obj(b, cfg->fake_dns);
        json_builder_end_object(b);
    }
    json_builder_end_array(b);

    // 4. Outbounds
    json_builder_set_member_name(b, "outbounds");
    json_builder_begin_array(b);

    // 4.1 Proxy outbound
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "tag"); json_builder_add_string_value(b, "proxy");
    json_builder_set_member_name(b, "protocol"); json_builder_add_string_value(b, scheme);

    json_builder_set_member_name(b, "settings");
    json_builder_begin_object(b);
    if (g_strcmp0(scheme, "vless") == 0) {
        json_builder_set_member_name(b, "vnext");
        json_builder_begin_array(b);
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "address"); json_builder_add_string_value(b, host);
        json_builder_set_member_name(b, "port"); json_builder_add_int_value(b, port);
        json_builder_set_member_name(b, "users");
        json_builder_begin_array(b);
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "id"); json_builder_add_string_value(b, uuid ? uuid : "");
        json_builder_set_member_name(b, "encryption"); json_builder_add_string_value(b, "none");
        if (*flow) {
            json_builder_set_member_name(b, "flow"); json_builder_add_string_value(b, flow);
        }
        json_builder_end_object(b);
        json_builder_end_array(b);
        json_builder_end_object(b);
        json_builder_end_array(b);
    } else if (g_strcmp0(scheme, "trojan") == 0) {
        json_builder_set_member_name(b, "servers");
        json_builder_begin_array(b);
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "address"); json_builder_add_string_value(b, host);
        json_builder_set_member_name(b, "port"); json_builder_add_int_value(b, port);
        json_builder_set_member_name(b, "password"); json_builder_add_string_value(b, uuid ? uuid : "");
        json_builder_end_object(b);
        json_builder_end_array(b);
    }
    json_builder_end_object(b);

    // StreamSettings
    json_builder_set_member_name(b, "streamSettings");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "network"); json_builder_add_string_value(b, type);
    json_builder_set_member_name(b, "security"); json_builder_add_string_value(b, security);

    if (cfg->fragment_enabled) {
        json_builder_set_member_name(b, "sockopt");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "dialerProxy");
        json_builder_add_string_value(b, "fragment");
        json_builder_end_object(b);
    }

    if (g_strcmp0(security, "reality") == 0) {
        json_builder_set_member_name(b, "realitySettings");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "serverName"); json_builder_add_string_value(b, sni);
        json_builder_set_member_name(b, "fingerprint"); json_builder_add_string_value(b, fp);
        json_builder_set_member_name(b, "publicKey"); json_builder_add_string_value(b, pbk);
        json_builder_set_member_name(b, "shortId"); json_builder_add_string_value(b, sid);
        json_builder_end_object(b);
    } else if (g_strcmp0(security, "tls") == 0) {
        json_builder_set_member_name(b, "tlsSettings");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "serverName"); json_builder_add_string_value(b, sni);
        json_builder_set_member_name(b, "fingerprint"); json_builder_add_string_value(b, fp);
        json_builder_end_object(b);
    }

    if (g_strcmp0(type, "ws") == 0) {
        json_builder_set_member_name(b, "wsSettings");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "path"); json_builder_add_string_value(b, path);
        json_builder_set_member_name(b, "headers");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "Host"); json_builder_add_string_value(b, net_host);
        json_builder_end_object(b);
        json_builder_end_object(b);
    } else if (g_strcmp0(type, "grpc") == 0) {
        json_builder_set_member_name(b, "grpcSettings");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "serviceName"); json_builder_add_string_value(b, service_name);
        json_builder_end_object(b);
    } else if (g_strcmp0(type, "httpupgrade") == 0) {
        json_builder_set_member_name(b, "httpupgradeSettings");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "path"); json_builder_add_string_value(b, path);
        json_builder_set_member_name(b, "host"); json_builder_add_string_value(b, net_host);
        json_builder_end_object(b);
    } else if (g_strcmp0(type, "xhttp") == 0) {
        json_builder_set_member_name(b, "xhttpSettings");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "path"); json_builder_add_string_value(b, path);
        json_builder_set_member_name(b, "host"); json_builder_add_string_value(b, net_host);
        json_builder_set_member_name(b, "mode"); json_builder_add_string_value(b, mode);
        json_builder_end_object(b);
    }

    json_builder_end_object(b); // streamSettings
    json_builder_end_object(b); // proxy outbound

    // 4.2 Fragment outbound
    if (cfg->fragment_enabled) {
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "tag"); json_builder_add_string_value(b, "fragment");
        json_builder_set_member_name(b, "protocol"); json_builder_add_string_value(b, "freedom");
        json_builder_set_member_name(b, "settings");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "fragment");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "packets");
        json_builder_add_string_value(b, (cfg->fragment_packets && *cfg->fragment_packets) ? cfg->fragment_packets : "tlshello");
        json_builder_set_member_name(b, "length");
        json_builder_add_string_value(b, (cfg->fragment_length && *cfg->fragment_length) ? cfg->fragment_length : "100-200");
        json_builder_set_member_name(b, "interval");
        json_builder_add_string_value(b, (cfg->fragment_interval && *cfg->fragment_interval) ? cfg->fragment_interval : "10-20");
        json_builder_end_object(b);
        json_builder_end_object(b);
        json_builder_end_object(b);
    }

    // 4.3 Direct outbound
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "tag"); json_builder_add_string_value(b, "direct");
    json_builder_set_member_name(b, "protocol"); json_builder_add_string_value(b, "freedom");
    json_builder_end_object(b);

    // 4.4 Block outbound
    if (cfg->block_ads) {
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "tag"); json_builder_add_string_value(b, "block");
        json_builder_set_member_name(b, "protocol"); json_builder_add_string_value(b, "blackhole");
        json_builder_end_object(b);
    }

    json_builder_end_array(b); // outbounds

    // 5. Routing
    json_builder_set_member_name(b, "routing");
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "domainStrategy");
    json_builder_add_string_value(b, "IPIfNonMatch");
    json_builder_set_member_name(b, "rules");
    json_builder_begin_array(b);

    json_builder_begin_object(b);
    json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "field");
    json_builder_set_member_name(b, "ip");
    json_builder_begin_array(b);
    json_builder_add_string_value(b, "geoip:private");
    json_builder_end_array(b);
    json_builder_set_member_name(b, "outboundTag"); json_builder_add_string_value(b, "direct");
    json_builder_end_object(b);

    if (cfg->block_ads) {
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "field");
        json_builder_set_member_name(b, "domain");
        json_builder_begin_array(b);
        json_builder_add_string_value(b, "geosite:category-ads-all");
        json_builder_end_array(b);
        json_builder_set_member_name(b, "outboundTag"); json_builder_add_string_value(b, "block");
        json_builder_end_object(b);
    }

    g_autoptr(GPtrArray) domains = parse_csv_list(cfg->custom_domains, TRUE);

    if (cfg->domain_filter_mode == DOMAIN_FILTER_ONLY && domains->len > 0) {
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "field");
        json_builder_set_member_name(b, "domain");
        json_builder_begin_array(b);
        for (guint i = 0; i < domains->len; i++) {
            json_builder_add_string_value(b, g_ptr_array_index(domains, i));
        }
        json_builder_end_array(b);
        json_builder_set_member_name(b, "outboundTag"); json_builder_add_string_value(b, "proxy");
        json_builder_end_object(b);

        json_builder_begin_object(b);
        json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "field");
        json_builder_set_member_name(b, "port"); json_builder_add_string_value(b, "0-65535");
        json_builder_set_member_name(b, "outboundTag"); json_builder_add_string_value(b, "direct");
        json_builder_end_object(b);
    } else {
        if (cfg->domain_filter_mode == DOMAIN_FILTER_EXCLUDE && domains->len > 0) {
            json_builder_begin_object(b);
            json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "field");
            json_builder_set_member_name(b, "domain");
            json_builder_begin_array(b);
            for (guint i = 0; i < domains->len; i++) {
                json_builder_add_string_value(b, g_ptr_array_index(domains, i));
            }
            json_builder_end_array(b);
            json_builder_set_member_name(b, "outboundTag"); json_builder_add_string_value(b, "direct");
            json_builder_end_object(b);
        }

        if (cfg->bypass_ru) {
            json_builder_begin_object(b);
            json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "field");
            json_builder_set_member_name(b, "domain");
            json_builder_begin_array(b);
            json_builder_add_string_value(b, "geosite:category-ru");
            json_builder_add_string_value(b, "regexp:.*\\.ru$");
            json_builder_add_string_value(b, "regexp:.*\\.su$");
            json_builder_add_string_value(b, "regexp:.*\\.рф$");
            json_builder_end_array(b);
            json_builder_set_member_name(b, "outboundTag"); json_builder_add_string_value(b, "direct");
            json_builder_end_object(b);

            json_builder_begin_object(b);
            json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, "field");
            json_builder_set_member_name(b, "ip");
            json_builder_begin_array(b);
            json_builder_add_string_value(b, "geoip:ru");
            json_builder_end_array(b);
            json_builder_set_member_name(b, "outboundTag"); json_builder_add_string_value(b, "direct");
            json_builder_end_object(b);
        }
    }

    json_builder_end_array(b);  // rules
    json_builder_end_object(b); // routing

    json_builder_end_object(b); // root

    g_autoptr(JsonGenerator) gen = json_generator_new();
    json_generator_set_pretty(gen, TRUE);
    g_autoptr(JsonNode) root = json_builder_get_root(b);
    json_generator_set_root(gen, root);

    return json_generator_to_data(gen, NULL);
}

gboolean generate_xray_config(const ProxyProfile *profile, const AppConfig *cfg, const char *out_path, GError **error) {
    g_autofree char *json = generate_xray_config_string(profile, cfg, error);
    if (!json) return FALSE;
    return g_file_set_contents(out_path, json, -1, error);
}
