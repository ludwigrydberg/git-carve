// SPDX-License-Identifier: MIT
/*
 * The state of the TUI, the one global it keeps (ui_int.h). Every layer
 * reads it, and it lives below them all.
 */
#include "ui/ui_int.h"

struct ui ui;
