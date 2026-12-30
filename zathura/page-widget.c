/* SPDX-License-Identifier: Zlib */

#include "page-widget.h"

#include <girara/utils.h>
#include <girara-gtk/callbacks.h>
#include <girara-gtk/settings.h>
#include <girara/datastructures.h>
#include <girara-gtk/session.h>
#include <string.h>
#include <glib/gi18n.h>
#include <math.h>

#include "links-internal.h"
#include "page.h"
#include "adjustment.h"
#include "render.h"
#include "utils.h"
#include "visual.h"
#include "shortcuts.h"
#include "zathura.h"
#include "document-widget.h"

typedef struct zathura_page_widget_private_s {
  ZathuraDocumentWidget* document_widget;        /**< Weak reference to the owning view */
  zathura_page_t* page;                          /**< Page object */
  zathura_t* zathura;                            /**< Zathura object */
  GdkTexture* texture;                           /**< Prepared page pixels */
  GdkTexture* thumbnail;                         /**< Prepared fallback pixels */
  zathura_device_factors_t texture_device_scale; /**< Device scale used to render the texture */
  ZathuraRenderer* renderer;
  ZathuraRenderRequest* render_request; /* Request object */
  unsigned int rotate;                  /**< Additional view rotation */
  double zoom;                          /**< Per-page view magnification */
  bool cached;                          /**< Cached state */

  struct {
    girara_list_t* list; /**< List of links on the page */
    bool retrieved;      /**< True if we already tried to retrieve the list of links */
    bool draw;           /**< True if links should be drawn */
    unsigned int offset; /**< Offset to the links */
    unsigned int n;      /**< Number */
  } links;

  struct {
    girara_list_t* list; /**< A list if there are search results that should be drawn */
    int current;         /**< The index of the current search result */
    bool draw;           /**< Draw search results */
  } search;

  struct {
    girara_list_t* list; /**< List of selection rectangles that should be drawn */
    bool draw;           /** Draw selection */
  } selection;

  struct {
    girara_list_t* list;       /**< List of rectangles of the keyboard selection */
    zathura_rectangle_t caret; /**< Bounding box of the character under the caret */
    gboolean draw_caret;       /**< Draw the caret */
    girara_list_t* labels;     /**< List of zathura_page_widget_label_t to jump to */
    girara_list_t* flash;      /**< List of rectangles of text that was just copied */
  } visual;

  struct {
    girara_list_t* list;      /**< List of images on the page */
    bool retrieved;           /**< True if we already tried to retrieve the list of images */
    zathura_image_t* current; /**< Image data of selected image */
  } images;

  struct {
    zathura_rectangle_t selection; /**< x1 y1: click point, x2 y2: current position */
    zathura_link_t* link;          /**< Link under the pointer */
  } mouse;

  struct {
    zathura_rectangle_t bounds; /**< Highlight bounds */
    bool draw;                  /**< Draw highlighted region */
  } highlighter;

  struct {
    girara_list_t* list; /**< List of signatures on the page */
    bool retrieved;      /**< True if we already tried to retrieve the list of signatures */
    bool draw;           /**< True if links should be drawn */
  } signatures;

  GtkWidget* image_popover;          /**< Lazily created image context menu */
  GSimpleActionGroup* image_actions; /**< Action group for the image popup */
} ZathuraPageWidgetPrivate;

G_DEFINE_TYPE_WITH_CODE(ZathuraPageWidget, zathura_page_widget, GTK_TYPE_WIDGET, G_ADD_PRIVATE(ZathuraPageWidget))

static bool page_widget_is_visible(ZathuraPageWidget* widget);
static void zathura_page_widget_snapshot(GtkWidget* widget, GtkSnapshot* snapshot);
static void zathura_page_widget_finalize(GObject* object);
static void zathura_page_widget_dispose(GObject* object);
static void zathura_page_widget_set_property(GObject* object, guint prop_id, const GValue* value, GParamSpec* pspec);
static void zathura_page_widget_get_property(GObject* object, guint prop_id, GValue* value, GParamSpec* pspec);
static void evaluate_link_at_mouse_position(ZathuraPageWidget* widget, int oldx, int oldy);
static void zathura_page_widget_popup_menu(GtkWidget* widget, double x, double y);
static void cb_menu_image_copy(GSimpleAction* action, GVariant* parameter, gpointer data);
static void cb_menu_image_save(GSimpleAction* action, GVariant* parameter, gpointer data);
static void cb_zathura_page_widget_button_press_event(GtkGestureClick* gesture, gint n_press, gdouble x, gdouble y,
                                                      gpointer data);
static void cb_zathura_page_widget_button_release_event(GtkGestureClick* gesture, gint n_press, gdouble x, gdouble y,
                                                        gpointer data);
static void cb_zathura_page_widget_motion_notify(GtkEventControllerMotion* controller, gdouble x, gdouble y,
                                                 gpointer data);
static void cb_zathura_page_widget_leave_notify(GtkEventControllerMotion* controller, gpointer data);
static void set_hovered_link(ZathuraPageWidget* page, zathura_link_t* link);
static void cb_update_surface(ZathuraRenderRequest* request, cairo_surface_t* surface, void* data);
static void cb_render_failed(ZathuraRenderRequest* request, ZathuraPageWidget* widget);
static void cb_cache_added(ZathuraRenderRequest* request, void* data);
static gboolean cb_zathura_page_widget_query_tooltip(GtkWidget* widget, int x, int y, gboolean keyboard_mode,
                                                     GtkTooltip* tooltip, gpointer data);
static void cb_cache_invalidated(ZathuraRenderRequest* request, void* data);
static bool surface_small_enough(cairo_surface_t* surface, size_t max_size, GdkTexture* old);
static cairo_surface_t* draw_thumbnail_image(cairo_surface_t* surface, size_t max_size);

enum properties_e {
  PROP_0,
  PROP_PAGE,
  PROP_ZATHURA,
  PROP_DRAW_LINKS,
  PROP_LINKS_OFFSET,
  PROP_LINKS_NUMBER,
  PROP_SEARCH_RESULTS,
  PROP_SEARCH_RESULTS_LENGTH,
  PROP_SEARCH_RESULTS_CURRENT,
  PROP_DRAW_SEARCH_RESULTS,
  PROP_LAST_VIEW,
  PROP_DRAW_SIGNATURES,
};

enum {
  TEXT_SELECTED,
  IMAGE_SELECTED,
  BUTTON_RELEASE,
  ENTER_LINK,
  LEAVE_LINK,
  RENDERED,
  RENDER_FAILED,
  LAST_SIGNAL,
};

static guint signals[LAST_SIGNAL] = {0};

static void zathura_page_widget_class_init(ZathuraPageWidgetClass* class) {
  /* overwrite methods */
  GtkWidgetClass* widget_class = GTK_WIDGET_CLASS(class);
  gtk_widget_class_set_layout_manager_type(widget_class, GTK_TYPE_BIN_LAYOUT);
  widget_class->snapshot = zathura_page_widget_snapshot;

  GObjectClass* object_class = G_OBJECT_CLASS(class);
  object_class->dispose      = zathura_page_widget_dispose;
  object_class->finalize     = zathura_page_widget_finalize;
  object_class->set_property = zathura_page_widget_set_property;
  object_class->get_property = zathura_page_widget_get_property;

  /* add properties */
  g_object_class_install_property(
      object_class, PROP_PAGE,
      g_param_spec_pointer("page", "page", "the page to draw",
                           G_PARAM_WRITABLE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property(
      object_class, PROP_ZATHURA,
      g_param_spec_pointer("zathura", "zathura", "the zathura instance",
                           G_PARAM_WRITABLE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property(object_class, PROP_DRAW_LINKS,
                                  g_param_spec_boolean("draw-links", "draw-links",
                                                       "Set to true if links should be drawn", FALSE,
                                                       G_PARAM_WRITABLE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property(object_class, PROP_LINKS_OFFSET,
                                  g_param_spec_int("offset-links", "offset-links", "Offset for the link numbers", 0,
                                                   INT_MAX, 0, G_PARAM_WRITABLE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property(object_class, PROP_LINKS_NUMBER,
                                  g_param_spec_int("number-of-links", "number-of-links", "Number of links", 0, INT_MAX,
                                                   0, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property(object_class, PROP_SEARCH_RESULTS,
                                  g_param_spec_pointer("search-results", "search-results",
                                                       "Set to the list of search results",
                                                       G_PARAM_WRITABLE | G_PARAM_READABLE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property(object_class, PROP_SEARCH_RESULTS_CURRENT,
                                  g_param_spec_int("search-current", "search-current", "The current search result", -1,
                                                   INT_MAX, 0,
                                                   G_PARAM_WRITABLE | G_PARAM_READABLE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property(object_class, PROP_SEARCH_RESULTS_LENGTH,
                                  g_param_spec_int("search-length", "search-length", "The number of search results", -1,
                                                   INT_MAX, 0, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property(object_class, PROP_DRAW_SEARCH_RESULTS,
                                  g_param_spec_boolean("draw-search-results", "draw-search-results",
                                                       "Set to true if search results should be drawn", FALSE,
                                                       G_PARAM_READABLE | G_PARAM_WRITABLE | G_PARAM_STATIC_STRINGS));
  g_object_class_install_property(object_class, PROP_DRAW_SIGNATURES,
                                  g_param_spec_boolean("draw-signatures", "draw-signatures",
                                                       "Set to true if signatures should be drawn", FALSE,
                                                       G_PARAM_WRITABLE | G_PARAM_STATIC_STRINGS));

  /* add signals */
  signals[TEXT_SELECTED] = g_signal_new("text-selected", ZATHURA_TYPE_PAGE_WIDGET, G_SIGNAL_RUN_LAST, 0, NULL, NULL,
                                        g_cclosure_marshal_generic, G_TYPE_NONE, 1, G_TYPE_STRING);

  signals[IMAGE_SELECTED] = g_signal_new("image-selected", ZATHURA_TYPE_PAGE_WIDGET, G_SIGNAL_RUN_LAST, 0, NULL, NULL,
                                         g_cclosure_marshal_generic, G_TYPE_NONE, 1, G_TYPE_OBJECT);

  signals[ENTER_LINK] = g_signal_new("enter-link", ZATHURA_TYPE_PAGE_WIDGET, G_SIGNAL_RUN_LAST, 0, NULL, NULL,
                                     g_cclosure_marshal_generic, G_TYPE_NONE, 1, G_TYPE_POINTER);

  signals[LEAVE_LINK] = g_signal_new("leave-link", ZATHURA_TYPE_PAGE_WIDGET, G_SIGNAL_RUN_LAST, 0, NULL, NULL,
                                     g_cclosure_marshal_generic, G_TYPE_NONE, 0);

  signals[BUTTON_RELEASE] = g_signal_new("scaled-button-release", ZATHURA_TYPE_PAGE_WIDGET, G_SIGNAL_RUN_LAST, 0, NULL,
                                         NULL, g_cclosure_marshal_generic, G_TYPE_NONE, 1, G_TYPE_POINTER);

  signals[RENDERED] = g_signal_new("rendered", ZATHURA_TYPE_PAGE_WIDGET, G_SIGNAL_RUN_LAST, 0, NULL, NULL,
                                   g_cclosure_marshal_generic, G_TYPE_NONE, 0);

  signals[RENDER_FAILED] = g_signal_new("render-failed", ZATHURA_TYPE_PAGE_WIDGET, G_SIGNAL_RUN_LAST, 0, NULL, NULL,
                                        g_cclosure_marshal_generic, G_TYPE_NONE, 0);
}

static void zathura_page_widget_init(ZathuraPageWidget* widget) {
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  priv->document_widget          = NULL;
  priv->page                     = NULL;
  priv->zathura                  = NULL;
  priv->texture                  = NULL;
  priv->thumbnail                = NULL;
  priv->renderer                 = NULL;
  priv->render_request           = NULL;
  priv->rotate                   = 0;
  priv->zoom                     = 1.0;
  priv->cached                   = false;

  priv->links.list      = NULL;
  priv->links.retrieved = false;
  priv->links.draw      = false;
  priv->links.offset    = 0;
  priv->links.n         = 0;

  priv->search.list    = NULL;
  priv->search.current = INT_MAX;
  priv->search.draw    = false;

  priv->selection.list = NULL;
  priv->selection.draw = false;

  priv->visual.list       = NULL;
  priv->visual.caret.x1   = 0.0;
  priv->visual.caret.y1   = 0.0;
  priv->visual.caret.x2   = 0.0;
  priv->visual.caret.y2   = 0.0;
  priv->visual.draw_caret = false;
  priv->visual.labels     = NULL;
  priv->visual.flash      = NULL;

  priv->images.list      = NULL;
  priv->images.retrieved = false;
  priv->images.current   = NULL;

  priv->mouse.selection.x1 = -1;
  priv->mouse.selection.y1 = -1;
  priv->mouse.selection.x2 = -1;
  priv->mouse.selection.y2 = -1;
  priv->mouse.link         = NULL;

  priv->highlighter.bounds.x1 = -1;
  priv->highlighter.bounds.y1 = -1;
  priv->highlighter.bounds.x2 = -1;
  priv->highlighter.bounds.y2 = -1;
  priv->highlighter.draw      = false;

  priv->signatures.list      = NULL;
  priv->signatures.retrieved = false;
  priv->signatures.draw      = false;

  priv->image_popover = NULL;
  priv->image_actions = g_simple_action_group_new();

  GtkGesture* click = gtk_gesture_click_new();
  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), 0);
  g_signal_connect(click, "pressed", G_CALLBACK(cb_zathura_page_widget_button_press_event), widget);
  g_signal_connect(click, "released", G_CALLBACK(cb_zathura_page_widget_button_release_event), widget);
  gtk_widget_add_controller(GTK_WIDGET(widget), GTK_EVENT_CONTROLLER(click));

  /* text of annotations */
  gtk_widget_set_has_tooltip(GTK_WIDGET(widget), TRUE);
  g_signal_connect(widget, "query-tooltip", G_CALLBACK(cb_zathura_page_widget_query_tooltip), NULL);

  GtkEventController* motion = gtk_event_controller_motion_new();
  g_signal_connect(motion, "motion", G_CALLBACK(cb_zathura_page_widget_motion_notify), widget);
  g_signal_connect(motion, "leave", G_CALLBACK(cb_zathura_page_widget_leave_notify), widget);
  gtk_widget_add_controller(GTK_WIDGET(widget), motion);

  /* image popup actions are looked up by the popover via the image prefix */
  static const GActionEntry image_action_entries[] = {
      {"copy", cb_menu_image_copy, NULL, NULL, NULL, {0, 0, 0}},
      {"save", cb_menu_image_save, NULL, NULL, NULL, {0, 0, 0}},
  };
  g_action_map_add_action_entries(G_ACTION_MAP(priv->image_actions), image_action_entries,
                                  G_N_ELEMENTS(image_action_entries), widget);
  gtk_widget_insert_action_group(GTK_WIDGET(widget), "image", G_ACTION_GROUP(priv->image_actions));
}

GtkWidget* zathura_page_widget_new(zathura_t* zathura, zathura_page_t* page, ZathuraRenderer* renderer,
                                   ZathuraDocumentWidget* document_widget) {
  g_return_val_if_fail(page != NULL && ZATHURA_IS_DOCUMENT_WIDGET(document_widget), NULL);
  g_return_val_if_fail(ZATHURA_IS_RENDERER(renderer), NULL);

  GObject* ret = g_object_new(ZATHURA_TYPE_PAGE_WIDGET, "page", page, "zathura", zathura, NULL);
  if (ret == NULL) {
    return NULL;
  }

  ZathuraPageWidget* widget      = ZATHURA_PAGE_WIDGET(ret);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  priv->document_widget          = document_widget;
  g_object_add_weak_pointer(G_OBJECT(document_widget), (gpointer*)&priv->document_widget);
  priv->renderer       = g_object_ref(renderer);
  priv->render_request = zathura_render_request_new(renderer, page);
  g_signal_connect_object(priv->render_request, "completed", G_CALLBACK(cb_update_surface), widget, 0);
  g_signal_connect_object(priv->render_request, "failed", G_CALLBACK(cb_render_failed), widget, 0);
  g_signal_connect_object(priv->render_request, "cache-added", G_CALLBACK(cb_cache_added), widget, 0);
  g_signal_connect_object(priv->render_request, "cache-invalidated", G_CALLBACK(cb_cache_invalidated), widget, 0);

  return GTK_WIDGET(ret);
}

static void zathura_page_widget_dispose(GObject* object) {
  ZathuraPageWidget* widget      = ZATHURA_PAGE_WIDGET(object);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  if (priv->document_widget != NULL) {
    g_object_remove_weak_pointer(G_OBJECT(priv->document_widget), (gpointer*)&priv->document_widget);
    priv->document_widget = NULL;
  }

  /* listeners must not keep a link of this page */
  set_hovered_link(widget, NULL);

  g_clear_object(&priv->render_request);
  g_clear_object(&priv->renderer);
  g_clear_object(&priv->texture);
  g_clear_object(&priv->thumbnail);
  g_clear_pointer(&priv->image_popover, gtk_widget_unparent);
  g_clear_object(&priv->image_actions);

  G_OBJECT_CLASS(zathura_page_widget_parent_class)->dispose(object);
}

static void zathura_page_widget_finalize(GObject* object) {
  ZathuraPageWidget* widget      = ZATHURA_PAGE_WIDGET(object);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  girara_list_free(priv->search.list);
  girara_list_free(priv->links.list);
  girara_list_free(priv->signatures.list);
  girara_list_free(priv->visual.list);
  girara_list_free(priv->visual.labels);
  girara_list_free(priv->visual.flash);
  girara_list_free(priv->images.list);
  girara_list_free(priv->selection.list);

  G_OBJECT_CLASS(zathura_page_widget_parent_class)->finalize(object);
}

static void ensure_links_loaded(ZathuraPageWidget* widget) {
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  if (!priv->links.retrieved) {
    priv->links.list      = zathura_page_links_get(priv->page, NULL);
    priv->links.retrieved = true;
    priv->links.n         = priv->links.list == NULL ? 0 : girara_list_size(priv->links.list);
  }
}

static zathura_link_t* link_at_point(ZathuraPageWidget* widget, double x, double y) {
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  ensure_links_loaded(widget);

  for (unsigned int i = 0; i < priv->links.n; ++i) {
    zathura_link_t* link           = girara_list_nth(priv->links.list, i);
    const zathura_rectangle_t rect = zathura_page_widget_recalc_rectangle(widget, zathura_link_get_position(link));
    if (rect.x1 <= x && rect.x2 >= x && rect.y1 <= y && rect.y2 >= y) {
      return link;
    }
  }

  return NULL;
}

static void zathura_page_widget_set_property(GObject* object, guint prop_id, const GValue* value, GParamSpec* pspec) {
  ZathuraPageWidget* page_widget = ZATHURA_PAGE_WIDGET(object);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(page_widget);

  switch (prop_id) {
  case PROP_PAGE:
    priv->page = g_value_get_pointer(value);
    break;
  case PROP_ZATHURA:
    priv->zathura = g_value_get_pointer(value);
    break;
  case PROP_DRAW_LINKS:
    priv->links.draw = g_value_get_boolean(value);
    /* get links */
    if (priv->links.draw) {
      ensure_links_loaded(page_widget);
    }

    if (priv->links.retrieved && priv->links.list != NULL) {
      gtk_widget_queue_draw(GTK_WIDGET(page_widget));
    }
    break;
  case PROP_LINKS_OFFSET:
    priv->links.offset = g_value_get_int(value);
    gtk_widget_queue_draw(GTK_WIDGET(page_widget));
    break;
  case PROP_SEARCH_RESULTS:
    if (priv->search.list != NULL && priv->search.draw) {
      gtk_widget_queue_draw(GTK_WIDGET(page_widget));
    }
    girara_list_free(priv->search.list);
    priv->search.list = g_value_get_pointer(value);
    if (priv->search.list != NULL && priv->search.draw) {
      priv->links.draw = FALSE;
      gtk_widget_queue_draw(GTK_WIDGET(page_widget));
    }
    priv->search.current = -1;
    break;
  case PROP_SEARCH_RESULTS_CURRENT: {
    g_return_if_fail(priv->search.list != NULL);
    if (priv->search.current >= 0 && priv->search.current < (signed)girara_list_size(priv->search.list)) {
      gtk_widget_queue_draw(GTK_WIDGET(page_widget));
    }
    int val = g_value_get_int(value);
    if (val < 0) {
      priv->search.current = girara_list_size(priv->search.list);
    } else {
      priv->search.current = val;
      if (priv->search.draw && val >= 0 && val < (signed)girara_list_size(priv->search.list)) {
        gtk_widget_queue_draw(GTK_WIDGET(page_widget));
      }
    }
    break;
  }
  case PROP_DRAW_SEARCH_RESULTS:
    priv->search.draw = g_value_get_boolean(value);

    if (priv->search.list != NULL) {
      gtk_widget_queue_draw(GTK_WIDGET(page_widget));
    }
    break;
  case PROP_DRAW_SIGNATURES:
    priv->signatures.draw = g_value_get_boolean(value);
    /* get links */
    if (priv->signatures.draw && !priv->signatures.retrieved) {
      priv->signatures.list      = zathura_page_get_signatures(priv->page, NULL);
      priv->signatures.retrieved = TRUE;
    }

    if (priv->signatures.retrieved && priv->signatures.list != NULL) {
      gtk_widget_queue_draw(GTK_WIDGET(page_widget));
    }
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
  }
}

static void zathura_page_widget_get_property(GObject* object, guint prop_id, GValue* value, GParamSpec* pspec) {
  ZathuraPageWidget* pageview    = ZATHURA_PAGE_WIDGET(object);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(pageview);

  switch (prop_id) {
  case PROP_LINKS_NUMBER:
    g_value_set_int(value, priv->links.n);
    break;
  case PROP_SEARCH_RESULTS_LENGTH:
    g_value_set_int(value, priv->search.list == NULL ? 0 : girara_list_size(priv->search.list));
    break;
  case PROP_SEARCH_RESULTS_CURRENT:
    g_value_set_int(value, priv->search.list == NULL ? -1 : priv->search.current);
    break;
  case PROP_SEARCH_RESULTS:
    g_value_set_pointer(value, priv->search.list);
    break;
  case PROP_DRAW_SEARCH_RESULTS:
    g_value_set_boolean(value, priv->search.draw);
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
  }
}

static bool page_widget_render_held(ZathuraPageWidget* widget) {
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  return priv->zathura->sync.initial_render_held && priv->document_widget == priv->zathura->ui.document_widget;
}

static bool page_widget_is_visible(ZathuraPageWidget* widget) {
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  return priv->document_widget != NULL &&
         zathura_document_widget_page_is_visible(priv->document_widget, zathura_page_get_index(priv->page));
}

static void page_widget_request_render(ZathuraPageWidget* widget, gint64 last_view_time) {
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  zathura_render_request(priv->render_request, last_view_time, zathura_page_widget_get_scale(widget),
                         zathura_document_widget_get_device_scale(priv->document_widget));
}

static bool page_widget_can_render(ZathuraPageWidget* widget) {
  return !page_widget_render_held(widget) && page_widget_is_visible(widget);
}

static zathura_device_factors_t get_safe_device_factors(cairo_surface_t* surface) {
  zathura_device_factors_t factors;
  cairo_surface_get_device_scale(surface, &factors.x, &factors.y);

  if (fabs(factors.x) < DBL_EPSILON) {
    factors.x = 1.0;
  }
  if (fabs(factors.y) < DBL_EPSILON) {
    factors.y = 1.0;
  }

  return factors;
}

static void snapshot_rectangle(GtkSnapshot* snapshot, zathura_rectangle_t rectangle, const GdkRGBA* color) {
  const graphene_rect_t bounds =
      GRAPHENE_RECT_INIT(rectangle.x1, rectangle.y1, rectangle.x2 - rectangle.x1, rectangle.y2 - rectangle.y1);

  gtk_snapshot_append_color(snapshot, color, &bounds);
}

static void snapshot_text(GtkSnapshot* snapshot, PangoLayout* layout, const GdkRGBA* color, float x, float y) {
  const graphene_point_t point = GRAPHENE_POINT_INIT(x, y);

  gtk_snapshot_save(snapshot);
  gtk_snapshot_translate(snapshot, &point);
  gtk_snapshot_append_layout(snapshot, layout, color);
  gtk_snapshot_restore(snapshot);
}

static void snapshot_set_label_font(GtkWidget* widget, PangoLayout* layout, zathura_t* zathura) {
  g_autofree char* font = NULL;
  girara_setting_get(zathura->ui.session, "font", &font);

  g_autoptr(PangoFontDescription) description =
      font != NULL
          ? pango_font_description_from_string(font)
          : pango_font_description_copy(pango_context_get_font_description(gtk_widget_get_pango_context(widget)));
  pango_font_description_set_weight(description, PANGO_WEIGHT_BOLD);
  pango_layout_set_font_description(layout, description);
}

static void snapshot_overlays(GtkWidget* widget, GtkSnapshot* snapshot, ZathuraPageWidgetPrivate* priv) {
  zathura_t* zathura            = priv->zathura;
  g_autoptr(PangoLayout) layout = NULL;
  if ((priv->links.draw && priv->links.n != 0) || (priv->signatures.draw && priv->signatures.list != NULL) ||
      priv->visual.labels != NULL) {
    layout = gtk_widget_create_pango_layout(widget, NULL);
  }

  // draw links
  if (priv->links.draw && priv->links.n != 0) {
    snapshot_set_label_font(widget, layout, zathura);

    unsigned int link_counter = 0;
    for (size_t idx = 0; idx != girara_list_size(priv->links.list); ++idx) {
      zathura_link_t* link = girara_list_nth(priv->links.list, idx);
      if (!link) {
        continue;
      }

      zathura_rectangle_t rectangle =
          zathura_page_widget_recalc_rectangle(ZATHURA_PAGE_WIDGET(widget), zathura_link_get_position(link));
      snapshot_rectangle(snapshot, rectangle, &zathura->ui.colors.highlight_color);

      g_autofree char* number = g_strdup_printf("%u", priv->links.offset + ++link_counter);
      pango_layout_set_text(layout, number, -1);
      const double baseline = pango_layout_get_baseline(layout) / (double)PANGO_SCALE;
      snapshot_text(snapshot, layout, &zathura->ui.colors.highlight_color_fg, rectangle.x1 + 1,
                    rectangle.y2 - 1 - baseline);
    }
    pango_layout_set_font_description(layout, NULL);
  }

  // draw signatures
  if (priv->signatures.draw && priv->signatures.list != NULL) {
    for (size_t idx = 0; idx != girara_list_size(priv->signatures.list); ++idx) {
      zathura_signature_info_t* signature = girara_list_nth(priv->signatures.list, idx);
      if (signature == NULL) {
        continue;
      }

      GdkRGBA color;
      char* text     = NULL;
      bool free_text = false;
      switch (signature->state) {
      case ZATHURA_SIGNATURE_VALID: {
        color = zathura->ui.colors.signature_success;

        g_autofree char* sig_time = g_date_time_format(signature->time, "%F %T");
        text = g_strdup_printf(_("Signature is valid.\nThis document is signed by\n  %s\non %s."), signature->signer,
                               sig_time);
        free_text = true;
        break;
      }
      case ZATHURA_SIGNATURE_CERTIFICATE_EXPIRED:
        color = zathura->ui.colors.signature_warning;
        text  = _("Signature certificate is expired.");
        break;
      case ZATHURA_SIGNATURE_CERTIFICATE_REVOKED:
        color = zathura->ui.colors.signature_error;
        text  = _("Signature certificate is revoked.");
        break;
      case ZATHURA_SIGNATURE_CERTIFICATE_UNTRUSTED:
        color = zathura->ui.colors.signature_error;
        text  = _("Signature certificate is not trusted.");
        break;
      case ZATHURA_SIGNATURE_CERTIFICATE_INVALID:
        color = zathura->ui.colors.signature_error;
        text  = _("Signature certificate is invalid.");
        break;
      default:
        color = zathura->ui.colors.signature_error;
        text  = _("Signature is invalid.");
      }

      const zathura_rectangle_t rectangle =
          zathura_page_widget_recalc_rectangle(ZATHURA_PAGE_WIDGET(widget), signature->position);
      snapshot_rectangle(snapshot, rectangle, &color);
      pango_layout_set_text(layout, text, -1);
      snapshot_text(snapshot, layout, &zathura->ui.colors.highlight_color_fg, rectangle.x1 + 1, rectangle.y1 + 1);

      if (free_text) {
        g_free(text);
      }
    }
  }

  // draw search results
  if (priv->search.list && priv->search.draw) {
    for (size_t idx = 0; idx != girara_list_size(priv->search.list); ++idx) {
      zathura_rectangle_t* rect = girara_list_nth(priv->search.list, idx);
      const GdkRGBA* color      = (int)idx == priv->search.current ? &zathura->ui.colors.highlight_color_active
                                                                   : &zathura->ui.colors.highlight_color;

      snapshot_rectangle(snapshot, zathura_page_widget_recalc_rectangle(ZATHURA_PAGE_WIDGET(widget), *rect), color);
    }
  }

  if (priv->selection.list && priv->selection.draw) {
    for (size_t idx = 0; idx != girara_list_size(priv->selection.list); ++idx) {
      zathura_rectangle_t* rect = girara_list_nth(priv->selection.list, idx);
      snapshot_rectangle(snapshot, zathura_page_widget_recalc_rectangle(ZATHURA_PAGE_WIDGET(widget), *rect),
                         &zathura->ui.colors.highlight_color);
    }
  }

  /* Keyboard selection and copied-text feedback share the selection highlight. */
  girara_list_t* const visual_layers[] = {priv->visual.list, priv->visual.flash};
  for (size_t layer = 0; layer != G_N_ELEMENTS(visual_layers); ++layer) {
    if (visual_layers[layer] == NULL) {
      continue;
    }
    for (size_t idx = 0; idx != girara_list_size(visual_layers[layer]); ++idx) {
      const zathura_rectangle_t* rect = girara_list_nth(visual_layers[layer], idx);
      snapshot_rectangle(snapshot, zathura_page_widget_recalc_rectangle(ZATHURA_PAGE_WIDGET(widget), *rect),
                         &zathura->ui.colors.highlight_color);
    }
  }

  if (priv->visual.draw_caret) {
    zathura_rectangle_t rectangle =
        zathura_page_widget_recalc_rectangle(ZATHURA_PAGE_WIDGET(widget), priv->visual.caret);
    /* Keep a visible caret for characters without width, such as a newline. */
    rectangle.x2 = rectangle.x1 + fmax(rectangle.x2 - rectangle.x1, 2.0);
    snapshot_rectangle(snapshot, rectangle, &zathura->ui.colors.visual_caret_color);
  }

  if (priv->visual.labels != NULL) {
    snapshot_set_label_font(widget, layout, zathura);
    for (size_t idx = 0; idx != girara_list_size(priv->visual.labels); ++idx) {
      const zathura_page_widget_label_t* label = girara_list_nth(priv->visual.labels, idx);
      zathura_rectangle_t rectangle =
          zathura_page_widget_recalc_rectangle(ZATHURA_PAGE_WIDGET(widget), label->position);
      pango_layout_set_text(layout, label->text, -1);
      int text_width = 0, text_height = 0;
      pango_layout_get_pixel_size(layout, &text_width, &text_height);

      const GdkRGBA color = zathura->ui.colors.highlight_color_active;
      if (label->outline) {
        const zathura_rectangle_t bounds =
            zathura_page_widget_recalc_rectangle(ZATHURA_PAGE_WIDGET(widget), label->bounds);
        const graphene_rect_t rect =
            GRAPHENE_RECT_INIT(bounds.x1, bounds.y1, bounds.x2 - bounds.x1, bounds.y2 - bounds.y1);
        GskRoundedRect outline;
        gsk_rounded_rect_init_from_rect(&outline, &rect, 0);
        const float widths[4]   = {2, 2, 2, 2};
        const GdkRGBA colors[4] = {color, color, color, color};
        gtk_snapshot_append_border(snapshot, &outline, widths, colors);
      }
      rectangle.x2 = rectangle.x1 + text_width + 4;
      rectangle.y2 = rectangle.y1 + text_height + 2;
      snapshot_rectangle(snapshot, rectangle, &color);
      snapshot_text(snapshot, layout, &zathura->ui.colors.highlight_color_fg, rectangle.x1 + 2, rectangle.y1 + 1);
    }
  }

  if (priv->highlighter.bounds.x1 != -1 && priv->highlighter.bounds.y1 != -1 && priv->highlighter.draw) {
    snapshot_rectangle(snapshot,
                       zathura_page_widget_recalc_rectangle(ZATHURA_PAGE_WIDGET(widget), priv->highlighter.bounds),
                       &zathura->ui.colors.highlight_color);
  }
}

static void snapshot_loading(GtkWidget* widget, GtkSnapshot* snapshot, ZathuraPageWidgetPrivate* priv) {
  GdkRGBA fg = priv->zathura->ui.colors.render_loading_fg;
  GdkRGBA bg = priv->zathura->ui.colors.render_loading_bg;
  if (zathura_renderer_recolor_enabled(priv->renderer)) {
    zathura_renderer_get_recolor_colors(priv->renderer, &bg, &fg);
  }

  const int width  = gtk_widget_get_width(widget);
  const int height = gtk_widget_get_height(widget);
  gtk_snapshot_append_color(snapshot, &bg, &GRAPHENE_RECT_INIT(0, 0, width, height));

  bool render_loading = true;
  girara_setting_get(priv->zathura->ui.session, "render-loading", &render_loading);
  if (render_loading) {
    g_autoptr(PangoLayout) layout        = gtk_widget_create_pango_layout(widget, _("Loading..."));
    g_autoptr(PangoFontDescription) font = pango_font_description_from_string("Sans");
    pango_font_description_set_absolute_size(font, 16 * PANGO_SCALE);
    pango_layout_set_font_description(layout, font);

    PangoRectangle ink;
    pango_layout_get_pixel_extents(layout, &ink, NULL);
    snapshot_text(snapshot, layout, &fg, (width - ink.width) * 0.5 - ink.x, (height - ink.height) * 0.5 - ink.y);
  }
}

static void zathura_page_widget_snapshot(GtkWidget* widget, GtkSnapshot* snapshot) {
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(ZATHURA_PAGE_WIDGET(widget));
  if (!priv->page) {
    return;
  }

  const int width  = gtk_widget_get_width(widget);
  const int height = gtk_widget_get_height(widget);
  gtk_snapshot_push_clip(snapshot, &GRAPHENE_RECT_INIT(0, 0, width, height));

  GdkTexture* texture = priv->texture ? priv->texture : priv->thumbnail;
  if (texture) {
    gtk_snapshot_save(snapshot);

    const unsigned int rotation = (zathura_document_widget_get_rotation(priv->document_widget) + priv->rotate) % 360;
    switch (rotation) {
    case 90:
      gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(width, 0));
      break;
    case 180:
      gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(width, height));
      break;
    case 270:
      gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(0, height));
      break;
    }
    gtk_snapshot_rotate(snapshot, rotation);

    const double image_width  = priv->texture != NULL ? gdk_texture_get_width(texture) / priv->texture_device_scale.x
                                                      : (rotation % 180 ? height : width);
    const double image_height = priv->texture != NULL ? gdk_texture_get_height(texture) / priv->texture_device_scale.y
                                                      : (rotation % 180 ? width : height);
#if GTK_CHECK_VERSION(4, 24, 0)
    /* snap to the pixel grid to keep the page sharp at fractional scales */
    gtk_snapshot_set_snap(snapshot, GSK_RECT_SNAP_ROUND);
#endif
    gtk_snapshot_append_texture(snapshot, texture, &GRAPHENE_RECT_INIT(0, 0, image_width, image_height));
    gtk_snapshot_restore(snapshot);
    if (priv->texture) {
      snapshot_overlays(widget, snapshot, priv);
    }
  } else {
    snapshot_loading(widget, snapshot, priv);
  }
  gtk_snapshot_pop(snapshot);

  /* Popovers are children but must not be clipped to the page. */
  if (priv->image_popover && gtk_widget_get_visible(priv->image_popover)) {
    gtk_widget_snapshot_child(widget, priv->image_popover, snapshot);
  }
}

static void zathura_page_widget_redraw_canvas(ZathuraPageWidget* pageview) {
  gtk_widget_queue_draw(GTK_WIDGET(pageview));
}

/* smaller than max to be replaced by actual renders */
#define THUMBNAIL_INITIAL_ZOOM 0.5
/* small enough to make bilinear downscaling fast */
#define THUMBNAIL_MAX_ZOOM 0.5

static bool surface_small_enough(cairo_surface_t* surface, size_t max_size, GdkTexture* old) {
  if (cairo_surface_get_type(surface) != CAIRO_SURFACE_TYPE_IMAGE) {
    return true;
  }

  const unsigned int width  = cairo_image_surface_get_width(surface);
  const unsigned int height = cairo_image_surface_get_height(surface);
  const size_t new_size     = width * height;
  if (new_size > max_size) {
    return false;
  }

  if (old) {
    const unsigned int width_old  = gdk_texture_get_width(old);
    const unsigned int height_old = gdk_texture_get_height(old);
    const size_t old_size         = width_old * height_old;
    if (new_size < old_size && new_size >= old_size * THUMBNAIL_MAX_ZOOM * THUMBNAIL_MAX_ZOOM) {
      return false;
    }
  }

  return true;
}

static cairo_surface_t* draw_thumbnail_image(cairo_surface_t* surface, size_t max_size) {
  unsigned int width  = cairo_image_surface_get_width(surface);
  unsigned int height = cairo_image_surface_get_height(surface);
  double scale        = sqrt((double)max_size / (width * height)) * THUMBNAIL_INITIAL_ZOOM;
  if (scale > THUMBNAIL_MAX_ZOOM) {
    scale = THUMBNAIL_MAX_ZOOM;
  }
  width  = MAX(1, (unsigned int)(width * scale));
  height = MAX(1, (unsigned int)(height * scale));

  zathura_device_factors_t device = get_safe_device_factors(surface);

  /* Keep physical pixels and logical device scale distinct. */
  cairo_surface_t* thumbnail = cairo_surface_create_similar_image(surface, CAIRO_FORMAT_RGB24, width, height);
  cairo_surface_set_device_scale(thumbnail, device.x, device.y);
  if (cairo_surface_status(thumbnail) != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(thumbnail);
    return NULL;
  }

  cairo_t* cairo = cairo_create(thumbnail);
  if (cairo_status(cairo) != CAIRO_STATUS_SUCCESS) {
    cairo_destroy(cairo);
    cairo_surface_destroy(thumbnail);
    return NULL;
  }

  cairo_scale(cairo, scale, scale);
  cairo_set_source_surface(cairo, surface, 0, 0);
  cairo_pattern_set_filter(cairo_get_source(cairo), CAIRO_FILTER_BILINEAR);
  cairo_set_operator(cairo, CAIRO_OPERATOR_SOURCE);
  cairo_paint(cairo);
  cairo_destroy(cairo);

  return thumbnail;
}

void zathura_page_widget_update_surface(ZathuraPageWidget* widget, cairo_surface_t* surface, bool keep_thumbnail) {
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  unsigned int thumbnail_size = 0;
  girara_setting_get(priv->zathura->ui.session, "page-thumbnail-size", &thumbnail_size);
  if (!thumbnail_size) {
    thumbnail_size = ZATHURA_PAGE_THUMBNAIL_DEFAULT_SIZE;
  }

  bool new_render = (priv->texture == NULL && priv->thumbnail == NULL);
  g_clear_object(&priv->texture);

  if (surface) {
    // TODO: Consider rendering directly into a cached GskCairoNode instead of
    // converting image surfaces to textures.  Recoloring and plugins not
    // directly supporting rendering to ciaro would still require a temporary
    // image surface.
    priv->texture              = texture_from_surface(surface);
    priv->texture_device_scale = get_safe_device_factors(surface);

    if (surface_small_enough(surface, thumbnail_size, priv->thumbnail)) {
      g_set_object(&priv->thumbnail, priv->texture);
    } else if (new_render) {
      cairo_surface_t* thumbnail = draw_thumbnail_image(surface, thumbnail_size);
      if (thumbnail != NULL) {
        priv->thumbnail = texture_from_surface(thumbnail);
        cairo_surface_destroy(thumbnail);
      }
    }
  } else if (!keep_thumbnail) {
    g_clear_object(&priv->thumbnail);
  }

  /* GTK keeps the last drawing until the next redraw, also when the surface was dropped */
  zathura_page_widget_redraw_canvas(widget);
}

bool zathura_page_widget_render(ZathuraPageWidget* widget) {
  g_return_val_if_fail(widget, false);

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  cairo_surface_t* surface =
      zathura_renderer_render_page(priv->renderer, priv->page, zathura_page_widget_get_scale(widget),
                                   zathura_document_widget_get_device_scale(priv->document_widget));
  if (!surface) {
    return false;
  }

  zathura_page_widget_update_surface(widget, surface, false);
  cairo_surface_destroy(surface);
  return true;
}

void zathura_page_widget_sync_size(ZathuraPageWidget* widget, bool keep_surface) {
  g_return_if_fail(widget);

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  unsigned int width  = 0;
  unsigned int height = 0;
  page_calc_size(priv->page, zathura_page_widget_get_scale(widget),
                 (zathura_document_widget_get_rotation(priv->document_widget) + priv->rotate) % 360, &height, &width);

  int old_width  = 0;
  int old_height = 0;
  gtk_widget_get_size_request(GTK_WIDGET(widget), &old_width, &old_height);
  if (keep_surface && old_width == (int)width && old_height == (int)height) {
    return;
  }

  if (!keep_surface) {
    zathura_page_widget_abort_render_request(widget);
    zathura_page_widget_update_surface(widget, NULL, true);
  }

  gtk_widget_set_size_request(GTK_WIDGET(widget), (int)width, (int)height);
  /* GTK4 resize requests do not imply a redraw. */
  zathura_page_widget_redraw_canvas(widget);
  if (!keep_surface && page_widget_can_render(widget)) {
    zathura_page_widget_update_view_time(widget);
  }
}

static void cb_update_surface(ZathuraRenderRequest* UNUSED(request), cairo_surface_t* surface, void* data) {
  ZathuraPageWidget* widget = data;
  g_return_if_fail(ZATHURA_IS_PAGE_WIDGET(widget));
  zathura_page_widget_update_surface(widget, surface, false);

  if (surface == NULL) {
    return;
  }

  /* the page is now parsed, correct its size if it differs from the placeholder */
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  zathura_page_widget_sync_size(widget, true);

  /* refresh the statusbar so the label of a freshly parsed current page shows up */
  if (zathura_page_label_is_number(priv->page) == false && zathura_page_get_label(priv->page, NULL) != NULL &&
      zathura_page_get_index(priv->page) == zathura_document_widget_get_current_page_number(priv->document_widget)) {
    statusbar_page_number_update(priv->zathura);
  }

  g_signal_emit(widget, signals[RENDERED], 0);
}

static void cb_render_failed(ZathuraRenderRequest* UNUSED(request), ZathuraPageWidget* widget) {
  g_signal_emit(widget, signals[RENDER_FAILED], 0);
}

static void cb_cache_added(ZathuraRenderRequest* UNUSED(request), void* data) {
  ZathuraPageWidget* widget = data;
  g_return_if_fail(ZATHURA_IS_PAGE_WIDGET(widget));

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  priv->cached                   = true;
}

static void cb_cache_invalidated(ZathuraRenderRequest* UNUSED(request), void* data) {
  ZathuraPageWidget* widget = data;
  g_return_if_fail(ZATHURA_IS_PAGE_WIDGET(widget));

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  if (zathura_page_widget_have_surface(widget) == true && priv->cached == true &&
      page_widget_is_visible(widget) == false) {
    /* The page was in the cache but got removed and is invisible, so get rid of
     * the surface. */
    zathura_page_widget_update_surface(widget, NULL, false);
  }
  priv->cached = false;
}

static void evaluate_link_at_mouse_position(ZathuraPageWidget* page, int oldx, int oldy) {
  zathura_link_t* link = link_at_point(page, oldx, oldy);
  if (link) {
    ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(page);
    zathura_link_evaluate(priv->zathura, link);
  }
}

zathura_link_t* zathura_page_widget_link_get(ZathuraPageWidget* widget, unsigned int index) {
  g_return_val_if_fail(widget != NULL, NULL);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  g_return_val_if_fail(priv != NULL, NULL);

  if (priv->links.list != NULL && index >= priv->links.offset &&
      girara_list_size(priv->links.list) > index - priv->links.offset) {
    return girara_list_nth(priv->links.list, index - priv->links.offset);
  } else {
    return NULL;
  }
}

static void rotate_point(ZathuraPageWidget* widget, double orig_x, double orig_y, double* x, double* y) {
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  const unsigned int rotation    = (zathura_document_widget_get_rotation(priv->document_widget) + priv->rotate) % 360;
  if (rotation == 0) {
    *x = orig_x;
    *y = orig_y;
    return;
  }

  /* the page's own size: its grid cell is wider or taller when the other pages are not rotated the same way */
  const double width  = gtk_widget_get_width(GTK_WIDGET(widget));
  const double height = gtk_widget_get_height(GTK_WIDGET(widget));
  switch (rotation) {
  case 90:
    *x = orig_y;
    *y = width - orig_x;
    break;
  case 180:
    *x = width - orig_x;
    *y = height - orig_y;
    break;
  case 270:
    *x = height - orig_y;
    *y = orig_x;
    break;
  default:
    *x = orig_x;
    *y = orig_y;
  }
}

girara_list_t* zathura_page_widget_get_selection(ZathuraPageWidget* widget) {
  g_return_val_if_fail(widget != NULL, NULL);

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  return priv->selection.draw == true ? priv->selection.list : NULL;
}

void zathura_page_widget_clear_selection(ZathuraPageWidget* widget) {
  g_return_if_fail(widget != NULL);

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  if (priv->selection.list != NULL) {
    girara_list_free(priv->selection.list);
    priv->selection.list = NULL;
  }
  priv->selection.draw   = false;
  priv->highlighter.draw = false;
  zathura_page_widget_redraw_canvas(widget);
}

static void cb_zathura_page_widget_button_press_event(GtkGestureClick* gesture, gint n_press, gdouble bx, gdouble by,
                                                      gpointer data) {
  GtkWidget* widget              = GTK_WIDGET(data);
  ZathuraPageWidget* page        = ZATHURA_PAGE_WIDGET(widget);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(page);

  const guint gbutton   = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));
  GdkModifierType state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gesture));

  /* yield to configured mouse bindings (dispatched by the view gestures) instead of starting a selection */
  girara_event_type_t etype = GIRARA_EVENT_BUTTON_PRESS;
  if (n_press == 2) {
    etype = GIRARA_EVENT_2BUTTON_PRESS;
  } else if (n_press == 3) {
    etype = GIRARA_EVENT_3BUTTON_PRESS;
  }
  if (priv->zathura != NULL && priv->zathura->ui.session != NULL &&
      girara_has_mouse_event(priv->zathura->ui.session, etype, gbutton, state) == true) {
    zathura_visual_mouse_cancel(priv->zathura);
    return;
  }

  if (gbutton == GDK_BUTTON_PRIMARY) {
    zathura_page_widget_clear_selection(page);

    if (n_press == 1) {
      /* clear pages with a selection already */
      if (priv->zathura != NULL && priv->zathura->ui.document_widget != NULL) {
        zathura_document_t* document = zathura_page_get_document(priv->page);
        if (document != NULL) {
          unsigned int number_of_pages = zathura_document_get_number_of_pages(document);
          for (unsigned int i = 0; i < number_of_pages; i++) {
            /* the widget exists only if the background fill already created it */
            ZathuraPageWidget* other_page = zathura_document_widget_get_page(priv->zathura->ui.document_widget, i);
            if (other_page == NULL) {
              continue;
            }
            ZathuraPageWidgetPrivate* other_priv = zathura_page_widget_get_instance_private(other_page);

            if (other_priv->selection.draw == true || other_priv->highlighter.draw == true) {
              zathura_page_widget_clear_selection(other_page);
            }
          }
        }
      }

      /* start the selection */
      double x, y;
      rotate_point(page, bx, by, &x, &y);
      priv->mouse.selection.x1 = x;
      priv->mouse.selection.y1 = y;
      priv->mouse.selection.x2 = x;
      priv->mouse.selection.y2 = y;

      /* the selection may continue on other pages */
      const double scale = zathura_page_widget_get_scale(ZATHURA_PAGE_WIDGET(widget));
      zathura_visual_mouse_press(priv->zathura, zathura_page_get_index(priv->page), x / scale, y / scale);
    } else if (n_press == 2 || n_press == 3) {
      /* abort the selection */
      priv->mouse.selection.x1 = -1;
      priv->mouse.selection.y1 = -1;
      priv->mouse.selection.x2 = -1;
      priv->mouse.selection.y2 = -1;
    }
  } else if (gbutton == GDK_BUTTON_SECONDARY && n_press == 1) {
    zathura_page_widget_popup_menu(widget, bx, by);
  }
}

static void cb_zathura_page_widget_button_release_event(GtkGestureClick* gesture, gint UNUSED(n_press), gdouble bx,
                                                        gdouble by, gpointer data) {
  GtkWidget* widget              = GTK_WIDGET(data);
  ZathuraPageWidget* page        = ZATHURA_PAGE_WIDGET(widget);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(page);

  const double scale = zathura_page_widget_get_scale(page);

  const int oldx        = bx;
  const int oldy        = by;
  const guint gbutton   = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));
  GdkModifierType state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gesture));

  /* signal payload, gtk4 events cannot be constructed by hand */
  scaled_button_release_event_t srelease = {.x = bx / scale, .y = by / scale, .button = gbutton, .state = state};
  g_signal_emit(page, signals[BUTTON_RELEASE], 0, &srelease);

  if (gbutton != GDK_BUTTON_PRIMARY) {
    return;
  }

  /* a selection over several pages is copied by the document-level tracker */
  if (zathura_visual_mouse_release(priv->zathura) == true) {
    priv->mouse.selection.x1 = -1;
    priv->mouse.selection.y1 = -1;
    priv->mouse.selection.x2 = -1;
    priv->mouse.selection.y2 = -1;
    return;
  }

  if (priv->mouse.selection.x2 == -1 && priv->mouse.selection.y2 == -1) {
    /* simple single click */
    /* get links */
    if (priv->zathura->global.double_click_follow) {
      evaluate_link_at_mouse_position(page, oldx, oldy);
    }
  } else {
    g_autofree char* text = NULL;
    if (priv->selection.list != NULL) {
      zathura_rectangle_t tmp = priv->mouse.selection;

      tmp.x1 /= scale;
      tmp.x2 /= scale;
      tmp.y1 /= scale;
      tmp.y2 /= scale;

      text = zathura_page_get_text(priv->page, tmp, NULL);
    }
    if (text != NULL && *text != '\0') {
      /* emit text-selected signal */
      g_signal_emit(page, signals[TEXT_SELECTED], 0, text);
    } else if (priv->zathura->global.double_click_follow == false) {
      evaluate_link_at_mouse_position(page, oldx, oldy);
    }
  }

  priv->mouse.selection.x1 = -1;
  priv->mouse.selection.y1 = -1;
  priv->mouse.selection.x2 = -1;
  priv->mouse.selection.y2 = -1;
}

void zathura_page_widget_set_visual(ZathuraPageWidget* widget, girara_list_t* selection,
                                    const zathura_rectangle_t* caret) {
  g_return_if_fail(widget != NULL);

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  girara_list_free(priv->visual.list);
  priv->visual.list       = selection;
  priv->visual.draw_caret = caret != NULL;
  if (caret != NULL) {
    priv->visual.caret = *caret;
  }
  zathura_page_widget_redraw_canvas(widget);
}

void zathura_page_widget_set_flash(ZathuraPageWidget* widget, girara_list_t* flash) {
  g_return_if_fail(widget != NULL);

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  girara_list_free(priv->visual.flash);
  priv->visual.flash = flash;
  zathura_page_widget_redraw_canvas(widget);
}

girara_list_t* zathura_page_widget_get_labels(ZathuraPageWidget* widget) {
  g_return_val_if_fail(widget != NULL, NULL);

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  return priv->visual.labels;
}

bool zathura_page_widget_has_flash(ZathuraPageWidget* widget) {
  g_return_val_if_fail(widget != NULL, false);

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  return priv->visual.flash != NULL;
}

void zathura_page_widget_set_labels(ZathuraPageWidget* widget, girara_list_t* labels) {
  g_return_if_fail(widget != NULL);

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  girara_list_free(priv->visual.labels);
  priv->visual.labels = labels;
  zathura_page_widget_redraw_canvas(widget);
}

void zathura_page_widget_update_mouse_selection(ZathuraPageWidget* widget, double x, double y) {
  g_return_if_fail(widget != NULL);

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  zathura_page_widget_clear_selection(widget);
  if (priv->mouse.selection.x1 == -1 && priv->mouse.selection.y1 == -1) {
    return;
  }

  /* calculate next selection */
  const double scale = zathura_page_widget_get_scale(widget);
  rotate_point(widget, x, y, &priv->mouse.selection.x2, &priv->mouse.selection.y2);

  zathura_rectangle_t selection = priv->mouse.selection;
  selection.x1 /= scale;
  selection.y1 /= scale;
  selection.x2 /= scale;
  selection.y2 /= scale;

  priv->selection.list = zathura_page_get_selection(priv->page, selection, NULL);
  if (priv->selection.list != NULL && girara_list_size(priv->selection.list) != 0) {
    priv->selection.draw = true;
    zathura_page_widget_redraw_canvas(widget);
  }
}

void zathura_page_widget_point_to_page(ZathuraPageWidget* widget, double x, double y, double* page_x, double* page_y) {
  g_return_if_fail(widget != NULL && page_x != NULL && page_y != NULL);

  const double scale = zathura_page_widget_get_scale(widget);
  rotate_point(widget, x, y, page_x, page_y);
  *page_x /= scale;
  *page_y /= scale;
}

static zathura_rectangle_t next_selection_rectangle(double basepoint_x, double basepoint_y, double next_x,
                                                    double next_y) {
  zathura_rectangle_t rect;

  /* make sure that x2 > x1 && y2 > y1 holds */
  if (next_x > basepoint_x) {
    rect.x1 = basepoint_x;
    rect.x2 = next_x;
  } else {
    rect.x1 = next_x;
    rect.x2 = basepoint_x;
  }
  if (next_y > basepoint_y) {
    rect.y1 = basepoint_y;
    rect.y2 = next_y;
  } else {
    rect.y1 = next_y;
    rect.y2 = basepoint_y;
  }

  return rect;
}

/* track the link under the pointer and tell listeners when it changes */
static void set_hovered_link(ZathuraPageWidget* page, zathura_link_t* link) {
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(page);
  if (priv->mouse.link == link) {
    return;
  }

  if (priv->mouse.link != NULL) {
    priv->mouse.link = NULL;
    g_signal_emit(page, signals[LEAVE_LINK], 0);
  }
  if (link != NULL) {
    priv->mouse.link = link;
    g_signal_emit(page, signals[ENTER_LINK], 0, link);
  }
}

static void cb_zathura_page_widget_motion_notify(GtkEventControllerMotion* controller, gdouble ex, gdouble ey,
                                                 gpointer data) {
  GtkWidget* widget              = GTK_WIDGET(data);
  ZathuraPageWidget* page        = ZATHURA_PAGE_WIDGET(widget);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(page);

  const double scale      = zathura_page_widget_get_scale(page);
  GdkModifierType evstate = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));

  if (evstate & GDK_BUTTON1_MASK) { /* holding left mouse button */
    if (evstate & priv->zathura->global.highlighter_modmask) {
      zathura_page_widget_clear_selection(page);
      double x, y;
      rotate_point(page, ex, ey, &x, &y);
      priv->highlighter.bounds = next_selection_rectangle(priv->mouse.selection.x1, priv->mouse.selection.y1, x, y);
      priv->highlighter.bounds.x1 /= scale;
      priv->highlighter.bounds.y1 /= scale;
      priv->highlighter.bounds.x2 /= scale;
      priv->highlighter.bounds.y2 /= scale;

      priv->highlighter.draw = true;
      zathura_page_widget_redraw_canvas(page);
    } else if (zathura_visual_mouse_motion(priv->zathura, page, ex, ey) == false) {
      zathura_page_widget_update_mouse_selection(page, ex, ey);
    }
  } else {
    set_hovered_link(page, link_at_point(page, ex, ey));
  }
}

static void cb_zathura_page_widget_leave_notify(GtkEventControllerMotion* UNUSED(controller), gpointer data) {
  ZathuraPageWidget* page        = ZATHURA_PAGE_WIDGET(data);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(page);

  bool keep_selection = false;
  girara_setting_get(priv->zathura->ui.session, "selection-keep-highlight", &keep_selection);

  if (keep_selection == false) {
    zathura_page_widget_clear_selection(page);
  }

  set_hovered_link(page, NULL);
}

/* show context menu for the image under the click position */
static void zathura_page_widget_popup_menu(GtkWidget* widget, double x, double y) {
  g_return_if_fail(widget != NULL);

  ZathuraPageWidget* page        = ZATHURA_PAGE_WIDGET(widget);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(page);

  if (priv->images.retrieved == false) {
    priv->images.list      = zathura_page_images_get(priv->page, NULL);
    priv->images.retrieved = true;
  }

  if (priv->images.list == NULL) {
    return;
  }

  /* find the image under the click position */
  zathura_image_t* image = NULL;
  for (size_t idx = 0; idx != girara_list_size(priv->images.list); ++idx) {
    zathura_image_t* image_it = girara_list_nth(priv->images.list, idx);
    zathura_rectangle_t rect  = zathura_page_widget_recalc_rectangle(ZATHURA_PAGE_WIDGET(widget), image_it->position);
    if (rect.x1 <= x && rect.x2 >= x && rect.y1 <= y && rect.y2 >= y) {
      image = image_it;
    }
  }

  if (image == NULL) {
    return;
  }

  priv->images.current = image;

  /* lazily create the popover so unused page widgets do not pay for it */
  /* keeping it alive across right clicks avoids the action lookup failure */
  /* when unparenting during the closed signal */
  if (priv->image_popover == NULL) {
    GMenu* model = g_menu_new();
    g_menu_append(model, _("Copy image"), "image.copy");
    g_menu_append(model, _("Save image as"), "image.save");

    priv->image_popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(model));
    g_object_unref(model);

    gtk_widget_set_parent(priv->image_popover, widget);
    gtk_popover_set_has_arrow(GTK_POPOVER(priv->image_popover), FALSE);
  }

  gtk_popover_set_pointing_to(GTK_POPOVER(priv->image_popover),
                              &(GdkRectangle){.x = (int)x, .y = (int)y, .width = 1, .height = 1});
  gtk_popover_popup(GTK_POPOVER(priv->image_popover));
}

static void cb_menu_image_copy(GSimpleAction* UNUSED(action), GVariant* UNUSED(parameter), gpointer data) {
  ZathuraPageWidget* page = ZATHURA_PAGE_WIDGET(data);
  g_return_if_fail(page != NULL);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(page);
  if (priv->images.current == NULL) {
    return;
  }

  cairo_surface_t* surface = zathura_page_image_get_cairo(priv->page, priv->images.current, NULL);
  if (surface == NULL) {
    return;
  }

  /* the image-selected signal carries a texture for the gtk4 clipboard */
  GdkTexture* texture = texture_from_surface(surface);
  if (texture != NULL) {
    g_signal_emit(page, signals[IMAGE_SELECTED], 0, texture);
    g_object_unref(texture);
  }
  cairo_surface_destroy(surface);

  priv->images.current = NULL;
}

static void cb_menu_image_save(GSimpleAction* UNUSED(action), GVariant* UNUSED(parameter), gpointer data) {
  ZathuraPageWidget* page = ZATHURA_PAGE_WIDGET(data);
  g_return_if_fail(page != NULL);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(page);
  if (priv->images.current == NULL || priv->images.list == NULL) {
    return;
  }

  /* generate the image identifier used by :export */
  unsigned int page_id  = zathura_page_get_index(priv->page) + 1;
  unsigned int image_id = 1;
  for (size_t idx = 0; idx != girara_list_size(priv->images.list); ++idx, ++image_id) {
    zathura_image_t* image_it = girara_list_nth(priv->images.list, idx);
    if (image_it == priv->images.current) {
      break;
    }
  }

  g_autofree char* export_command = g_strdup_printf(":export image-p%d-%d ", page_id, image_id);
  girara_argument_t argument      = {.n = 0, .data = export_command};
  sc_focus_inputbar(priv->zathura->ui.session, &argument, NULL, 0);

  priv->images.current = NULL;
}

void zathura_page_widget_update_view_time(ZathuraPageWidget* widget) {
  g_return_if_fail(ZATHURA_IS_PAGE_WIDGET(widget));
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  if (page_widget_is_visible(widget) == true) {
    zathura_render_request_update_view_time(priv->render_request);
  }
  if (priv->texture == NULL && !page_widget_render_held(widget)) {
    /* Prioritize smaller zoom jobs, as the larger ones may be superseded again. */
    int width = 0, height = 0;
    gtk_widget_get_size_request(GTK_WIDGET(widget), &width, &height);
    const gint64 penalty = priv->thumbnail != NULL ? (gint64)MAX(width, 0) * MAX(height, 0) : 0;
    page_widget_request_render(widget, g_get_real_time() + penalty);
  }
}

bool zathura_page_widget_have_surface(ZathuraPageWidget* widget) {
  g_return_val_if_fail(ZATHURA_IS_PAGE_WIDGET(widget), false);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  return priv->texture != NULL;
}

void zathura_page_widget_abort_render_request(ZathuraPageWidget* widget) {
  g_return_if_fail(ZATHURA_IS_PAGE_WIDGET(widget));
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  zathura_render_request_abort(priv->render_request);

  /* Make sure that if we are not cached and invisible, that there is no
   * surface.
   *
   * TODO: Maybe this should be moved somewhere else. */
  if (zathura_page_widget_have_surface(widget) == true && priv->cached == false) {
    zathura_page_widget_update_surface(widget, NULL, false);
  }
}

zathura_page_t* zathura_page_widget_get_page(ZathuraPageWidget* widget) {
  g_return_val_if_fail(widget, NULL);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  return priv->page;
}

void zathura_page_widget_clear_thumbnail(ZathuraPageWidget* widget) {
  g_return_if_fail(widget);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  g_clear_object(&priv->thumbnail);
  zathura_page_widget_redraw_canvas(widget);
}

unsigned int zathura_page_widget_get_rotation(ZathuraPageWidget* widget) {
  g_return_val_if_fail(widget, 0);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  return priv->rotate;
}

void zathura_page_widget_set_rotation(ZathuraPageWidget* widget, unsigned int rotation) {
  g_return_if_fail(widget);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  priv->rotate = rotation % 360;
}

double zathura_page_widget_get_zoom(ZathuraPageWidget* widget) {
  g_return_val_if_fail(widget, 1.0);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  return priv->zoom;
}

void zathura_page_widget_set_zoom(ZathuraPageWidget* widget, double zoom) {
  g_return_if_fail(ZATHURA_IS_PAGE_WIDGET(widget));
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  priv->zoom = zoom;
}

double zathura_page_widget_get_scale(ZathuraPageWidget* widget) {
  g_return_val_if_fail(ZATHURA_IS_PAGE_WIDGET(widget), 0.0);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);

  return zathura_document_widget_get_scale(priv->document_widget) * priv->zoom;
}

zathura_rectangle_t zathura_page_widget_recalc_rectangle(ZathuraPageWidget* widget, zathura_rectangle_t rectangle) {
  if (widget == NULL) {
    return rectangle;
  }

  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(widget);
  zathura_page_t* page           = priv->page;
  if (priv->document_widget == NULL) {
    return rectangle;
  }

  double page_height = zathura_page_get_height(page);
  double page_width  = zathura_page_get_width(page);
  double scale       = zathura_page_widget_get_scale(widget);

  zathura_rectangle_t tmp = rotate_rectangle(
      rectangle,
      (zathura_document_widget_get_rotation(priv->document_widget) + zathura_page_widget_get_rotation(widget)) % 360,
      page_height, page_width);
  tmp.x1 *= scale;
  tmp.x2 *= scale;
  tmp.y1 *= scale;
  tmp.y2 *= scale;

  return tmp;
}

static gboolean cb_zathura_page_widget_query_tooltip(GtkWidget* widget, int x, int y, gboolean keyboard_mode,
                                                     GtkTooltip* tooltip, gpointer UNUSED(data)) {
  ZathuraPageWidget* page_widget = ZATHURA_PAGE_WIDGET(widget);
  ZathuraPageWidgetPrivate* priv = zathura_page_widget_get_instance_private(page_widget);
  if (keyboard_mode == TRUE || priv->page == NULL) {
    return FALSE;
  }

  girara_list_t* annotations = zathura_page_get_annotation_texts(priv->page);
  for (size_t i = 0; annotations != NULL && i < girara_list_size(annotations); ++i) {
    const zathura_annotation_t* annotation = girara_list_nth(annotations, i);
    const size_t n_rects                   = annotation->n_quads != 0 ? annotation->n_quads : 1;
    for (size_t n = 0; n < n_rects; ++n) {
      const zathura_rectangle_t rect = zathura_page_widget_recalc_rectangle(
          page_widget, annotation->n_quads != 0 ? annotation->quads[n] : annotation->rect);
      if (x >= rect.x1 && x <= rect.x2 && y >= rect.y1 && y <= rect.y2) {
        const GdkRectangle area = {rect.x1, rect.y1, rect.x2 - rect.x1, rect.y2 - rect.y1};
        gtk_tooltip_set_text(tooltip, annotation->contents);
        gtk_tooltip_set_tip_area(tooltip, &area);
        return TRUE;
      }
    }
  }
  return FALSE;
}
