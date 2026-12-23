/* SPDX-License-Identifier: Zlib */

#include "adjustment.h"

#include <math.h>

#include "document-widget.h"
#include "page.h"
#include "page-widget.h"
#include "zathura.h"

double page_calc_size(zathura_page_t* page, double scale, unsigned int rotation, unsigned int* page_height,
                      unsigned int* page_width) {
  g_return_val_if_fail(page != NULL && page_height != NULL && page_width != NULL, 0.0);

  const double height = zathura_page_get_height(page);
  const double width  = zathura_page_get_width(page);

  if (rotation % 180 != 0) {
    *page_width  = round(height * scale);
    *page_height = round(width * scale);
    scale        = MAX(*page_width / height, *page_height / width);
  } else {
    *page_width  = round(width * scale);
    *page_height = round(height * scale);
    scale        = MAX(*page_width / width, *page_height / height);
  }

  return scale;
}

double page_calc_height_width(ZathuraDocumentWidget* widget, zathura_page_t* page, unsigned int* page_height,
                              unsigned int* page_width, bool rotate) {
  g_return_val_if_fail(widget != NULL && page != NULL, 0.0);

  ZathuraPageWidget* page_widget = zathura_document_widget_get_page(widget, zathura_page_get_index(page));

  double scale          = zathura_document_widget_get_scale(widget);
  unsigned int rotation = rotate ? zathura_document_widget_get_rotation(widget) : 0;

  if (page_widget) {
    scale *= zathura_page_widget_get_zoom(page_widget);
    if (rotate) {
      rotation = (rotation + zathura_page_widget_get_rotation(page_widget)) % 360;
    }
  }

  return page_calc_size(page, scale, rotation, page_height, page_width);
}

unsigned int position_to_page_number(zathura_t* zathura, double pos_x, double pos_y) {
  g_return_val_if_fail(zathura != NULL, 0);

  zathura_document_t* document = zathura_get_document(zathura);
  g_return_val_if_fail(document != NULL, 0);

  ZathuraDocumentWidget* doc_widget = ZATHURA_DOCUMENT_WIDGET(zathura->ui.document_widget);

  unsigned int doc_width, doc_height;
  zathura_document_widget_get_document_size(doc_widget, &doc_height, &doc_width);

  unsigned int c0   = zathura_document_widget_get_first_page_column(doc_widget);
  unsigned int npag = zathura_document_get_number_of_pages(document);
  unsigned int ncol = zathura_document_widget_get_pages_per_row(doc_widget);
  unsigned int nrow = (npag + c0 - 1 + ncol - 1) / ncol;

  // This could be done using binary search if linear is too slow
  unsigned int row = 0;
  for (unsigned int i = 0; i < nrow; i++) {
    unsigned int row_pos, row_height;
    zathura_document_widget_get_row(doc_widget, i, &row_pos, &row_height);

    if (pos_y * doc_height <= row_pos + row_height) {
      row = i;
      break;
    }
  }

  gboolean right_to_left = FALSE;
  g_object_get(doc_widget, "pages-right-to-left", &right_to_left, NULL);

  /* count the columns from the side of the first page */
  unsigned int col = 0;
  for (unsigned int i = 0; i < ncol; i++) {
    unsigned int col_pos, col_width;
    zathura_document_widget_get_col(doc_widget, right_to_left ? ncol - 1 - i : i, &col_pos, &col_width);

    if (right_to_left ? pos_x * doc_width >= col_pos : pos_x * doc_width <= col_pos + col_width) {
      col = i;
      break;
    }
  }

  unsigned int page = ncol * (row % nrow) + (col % ncol);
  if (page < c0 - 1) {
    return 0;
  } else {
    return MIN(page - (c0 - 1), npag - 1);
  }
}

void page_number_to_position(ZathuraDocumentWidget* widget, unsigned int page_number, double xalign, double yalign,
                             double* pos_x, double* pos_y) {
  g_return_if_fail(widget != NULL);
  g_return_if_fail(zathura_document_widget_get_document(widget) != NULL);

  /* sizes of page cell, viewport and document */
  unsigned int cell_height = 0, cell_width = 0;
  zathura_document_widget_get_cell_size(widget, page_number, &cell_height, &cell_width);

  unsigned int cell_pos_x = 0, cell_pos_y = 0;
  zathura_document_widget_get_cell_pos(widget, page_number, &cell_pos_x, &cell_pos_y);

  unsigned int view_height = 0, view_width = 0;
  zathura_document_widget_get_viewport_size(widget, &view_height, &view_width);

  unsigned int doc_height = 0, doc_width = 0;
  zathura_document_widget_get_document_size(widget, &doc_height, &doc_width);

  int mode = DOCUMENT_WIDGET_GRID;
  g_object_get(widget, "layout-mode", &mode, NULL);
  if (mode == DOCUMENT_WIDGET_SINGLE) {
    zathura_document_t* document = zathura_document_widget_get_document(widget);
    page_calc_height_width(widget, zathura_document_get_page(document, page_number), &doc_height, &doc_width, true);
    cell_height = doc_height;
    cell_width  = doc_width;
    cell_pos_x  = 0;
    cell_pos_y  = 0;
  }

  /* compute the shift to align to the viewport. If the page fits to viewport, just center it. */
  double shift_x = 0.5;
  double shift_y = 0.5;
  if (cell_width > view_width) {
    shift_x = 0.5 + (xalign - 0.5) * ((double)cell_width - (double)view_width) / (double)cell_width;
  }

  if (cell_height > view_height) {
    shift_y = 0.5 + (yalign - 0.5) * ((double)cell_height - (double)view_height) / (double)cell_height;
  }

  /* compute the position */
  if (pos_x) {
    *pos_x = ((double)cell_pos_x + shift_x * cell_width) / (double)doc_width;
  }
  if (pos_y) {
    *pos_y = ((double)cell_pos_y + shift_y * cell_height) / (double)doc_height;
  }
}

gdouble zathura_adjustment_get_ratio(GtkAdjustment* adjustment) {
  gdouble lower     = gtk_adjustment_get_lower(adjustment);
  gdouble upper     = gtk_adjustment_get_upper(adjustment);
  gdouble page_size = gtk_adjustment_get_page_size(adjustment);
  gdouble value     = gtk_adjustment_get_value(adjustment);

  return (value - lower + page_size / 2.0) / (upper - lower);
}

/* keep the value inside the scrollable range */
static gdouble clamp_to_range(GtkAdjustment* adjustment, gdouble value) {
  const gdouble lower = gtk_adjustment_get_lower(adjustment);
  /* the page can be wider than the content, keep the upper bound at or above the lower one */
  const gdouble upper_m_size =
      MAX(lower, gtk_adjustment_get_upper(adjustment) - gtk_adjustment_get_page_size(adjustment));

  return CLAMP(value, lower, upper_m_size);
}

/* the ratio marks the middle of the view */
static gdouble value_for_ratio(GtkAdjustment* adjustment, gdouble ratio) {
  const gdouble lower     = gtk_adjustment_get_lower(adjustment);
  const gdouble upper     = gtk_adjustment_get_upper(adjustment);
  const gdouble page_size = gtk_adjustment_get_page_size(adjustment);

  return (upper - lower) * ratio + lower - page_size / 2.0;
}

void zathura_adjustment_set_value(GtkAdjustment* adjustment, gdouble value) {
  gtk_adjustment_set_value(adjustment, clamp_to_range(adjustment, value));
}

void zathura_adjustment_set_value_from_ratio(GtkAdjustment* adjustment, gdouble ratio) {
  zathura_adjustment_set_value(adjustment, value_for_ratio(adjustment, ratio));
}

bool zathura_adjustment_value_matches_ratio(GtkAdjustment* adjustment, gdouble ratio) {
  const gdouble expected = clamp_to_range(adjustment, value_for_ratio(adjustment, ratio));

  /* the value is rounded, so compare within a pixel */
  return fabs(gtk_adjustment_get_value(adjustment) - expected) < 1.0;
}
