#pragma once
#include <gio/gio.h>
#if WP_HEADERS
#include <wp/wp.h>
#else
// Public 0.5 C entry points on distributions shipping only the runtime.
// All WP instances are opaque. Never access private structures or vtables.
extern "C" {
struct WpCore;
struct WpConf;
struct WpObject;
struct WpProperties;
struct WpProxy;
struct WpPipewireObject;
struct WpGlobalProxy;
struct WpNode;
struct WpObjectManager;
struct WpIterator;
struct WpSpaPod;
struct WpMetadata;
enum WpInitFlags { WP_INIT_PIPEWIRE = 1, WP_INIT_SPA_TYPES = 2 };
enum { WP_PROXY_FEATURE_BOUND = 1, WP_PIPEWIRE_OBJECT_FEATURES_MINIMAL = 17,
       WP_PIPEWIRE_OBJECT_FEATURE_PARAM_PROFILE = 128, WP_METADATA_FEATURE_DATA = 65536 };
void wp_init(WpInitFlags);
WpCore *wp_core_new(GMainContext *, WpConf *, WpProperties *);
gboolean wp_core_connect(WpCore *);
gboolean wp_core_is_connected(WpCore *);
void wp_core_disconnect(WpCore *);
gboolean wp_core_sync(WpCore *, GCancellable *, GAsyncReadyCallback, gpointer);
gboolean wp_core_sync_finish(WpCore *, GAsyncResult *, GError **);
void wp_core_install_object_manager(WpCore *, WpObjectManager *);
WpObjectManager *wp_object_manager_new();
void wp_object_manager_add_interest(WpObjectManager *, GType, ...);
void wp_object_manager_request_object_features(WpObjectManager *, GType, guint);
gboolean wp_object_manager_is_installed(WpObjectManager *);
WpIterator *wp_object_manager_new_iterator(WpObjectManager *);
gboolean wp_iterator_next(WpIterator *, GValue *);
void wp_iterator_unref(WpIterator *);
GType wp_node_get_type();
GType wp_device_get_type();
GType wp_port_get_type();
GType wp_link_get_type();
GType wp_metadata_get_type();
guint32 wp_proxy_get_bound_id(WpProxy *);
const gchar *wp_pipewire_object_get_property(WpPipewireObject *, const gchar *);
WpIterator *wp_pipewire_object_enum_params_sync(WpPipewireObject *, const gchar *, WpSpaPod *);
gboolean wp_spa_pod_get_object(WpSpaPod *, const gchar **, ...);
WpProperties *wp_properties_new_empty();
gint wp_properties_set(WpProperties *, const gchar *, const gchar *);
WpProperties *wp_global_proxy_get_global_properties(WpGlobalProxy *);
const gchar *wp_properties_get(WpProperties *, const gchar *);
void wp_properties_unref(WpProperties *);
const gchar *wp_metadata_find(WpMetadata *, guint32, const gchar *, const gchar **);
void wp_global_proxy_request_destroy(WpGlobalProxy *);
WpNode *wp_node_new_from_factory(WpCore *, const gchar *, WpProperties *);
void wp_object_activate(WpObject *, guint, GCancellable *, GAsyncReadyCallback, gpointer);
gboolean wp_object_activate_finish(WpObject *, GAsyncResult *, GError **);
}
#endif
