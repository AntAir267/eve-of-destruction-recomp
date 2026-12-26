/*
 * settings.h - the settings file (settings.c). main.c calls these in this
 * order: init before the port's defaults, default beside each of them,
 * finish after the last.
 */
#ifndef EOD_SETTINGS_H
#define EOD_SETTINGS_H

#if defined(XBOXRECOMP_HAVE_OVERLAY)
#include "overlay/xbox_settings.h"
/* This port's own settings, in the order settings.c registers them. */
#define EOD_XS_SKIP_INTRO   ((xs_id)(XS_TITLE_0 + 0))
#define EOD_XS_CAR_DETAIL   ((xs_id)(XS_TITLE_0 + 1))
#define EOD_XS_SHADOW_REACH ((xs_id)(XS_TITLE_0 + 2))
#endif

/* recomp_hooks.c: the car detail or shadow reach changed; read them again. */
void eod_graphics_options_changed(void);

void eod_settings_init(const char *save_dir);
void eod_settings_default(const char *name, const char *value);
void eod_settings_finish(void);

#endif
