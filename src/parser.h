#ifndef PARSER_H
#define PARSER_H

#include <glib.h>

typedef enum {
    PROXY_MODE_SYSTEM = 0,
    PROXY_MODE_MANUAL = 1,
    PROXY_MODE_TUN    = 2
} ProxyMode;

typedef enum {
    DOMAIN_FILTER_OFF     = 0,
    DOMAIN_FILTER_ONLY    = 1,
    DOMAIN_FILTER_EXCLUDE = 2
} DomainFilterMode;

typedef enum {
    XRAY_LOG_NONE    = 0,
    XRAY_LOG_ERROR   = 1,
    XRAY_LOG_WARNING = 2,
    XRAY_LOG_INFO    = 3,
    XRAY_LOG_DEBUG   = 4
} XrayLogLevel;

typedef struct {
    ProxyMode mode;
    int socks_port;
    int http_port;
    gboolean allow_lan;
    gboolean bypass_ru;
    gboolean block_ads;
    gboolean auto_connect;
    DomainFilterMode domain_filter_mode;
    char *custom_domains;
    char *selected_uri;

    /* DNS */
    char *dns_servers;
    gboolean fake_dns;

    /* Фрагментация */
    gboolean fragment_enabled;
    char *fragment_packets;
    char *fragment_length;
    char *fragment_interval;

    /* Логирование */
    XrayLogLevel log_level;

    /* Геометрия окна */
    int win_width;
    int win_height;
    gboolean win_maximized;
    gboolean win_fullscreen;

    /* Подписка */
    char *sub_url;
    char *sub_title;
    guint64 sub_upload;
    guint64 sub_download;
    guint64 sub_total;
    gint64 sub_expire;
} AppConfig;

typedef struct {
    char *name;
    char *raw_uri;
    char *host;
    int port;
    char *protocol_info;
} ProxyProfile;

void app_config_init_defaults(AppConfig *cfg);
void app_config_clear(AppConfig *cfg);
void app_config_load(AppConfig *cfg, const char *filepath);
gboolean app_config_save(const AppConfig *cfg, const char *filepath, GError **error);

void parse_subscription_userinfo(const char *header, AppConfig *cfg);

ProxyProfile *parse_single_uri(const char *line);
void proxy_profile_free(ProxyProfile *p);
GList *parse_import_text(const char *text);

char *generate_xray_config_string(const ProxyProfile *profile, const AppConfig *cfg, GError **error);
gboolean generate_xray_config(const ProxyProfile *profile, const AppConfig *cfg, const char *out_path, GError **error);

gboolean save_profiles_to_file(GList *profiles, const char *filepath, GError **error);
GList *load_profiles_from_file(const char *filepath);

#endif
