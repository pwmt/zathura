/* SPDX-License-Identifier: Zlib */

#ifndef ZATHURA_SECURITY_CONTEXT_H
#define ZATHURA_SECURITY_CONTEXT_H

#include <stdbool.h>

/**
 * Open the display as a sandboxed client if the Wayland compositor supports it
 *
 * Prints a warning if the compositor still offers interfaces that allow a sandbox escape.
 *
 * @return false if there is no display
 */
bool security_context_open_display(void);

#endif
