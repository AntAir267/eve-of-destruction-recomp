/*
 * pc_menu.h - this port's settings in the game's own menus (pc_menu.c), for
 * the hooks in recomp_hooks.c.
 */
#ifndef EOD_PC_MENU_H
#define EOD_PC_MENU_H

#include <stdint.h>

/* What open changed in a dialog's description, for close to put back; the
 * caller's, since a dialog can open another. */
typedef struct { int screen; uint32_t items, callback; } eod_menu_was;

/* Around the dialog runner 0x000D3EE0 (dlg: its description). open: before;
 * close: after, with the result it returned. */
void eod_menu_open(uint32_t dlg, eod_menu_was *was);
void eod_menu_close(uint32_t dlg, const eod_menu_was *was, uint32_t result);
/* The key handler this port's QUIT prompt uses (hooks on 0x000F5290): 1 when
 * the press was QUIT's and is dealt with, 0 when it is the game's own. */
int eod_menu_quit_pressed(void);
/* The layout loader 0x000D3FC0 returned `layout` for `name`. */
void eod_menu_layout(uint32_t name, uint32_t layout);

#endif
