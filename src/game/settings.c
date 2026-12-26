/*
 * settings.c - the settings file: AntBox's settings (the F1 menu's, and the
 * rows of pc_menu.c) in settings.toml beside the saves. Without the calls
 * here the runtime takes a change but never keeps it.
 */
#include "settings.h"

#include <stdio.h>
#include <stdlib.h>

#if defined(XBOXRECOMP_HAVE_OVERLAY)
#include "overlay/xbox_settings.h"
#include "platform/recomp_env.h"

static void graphics_apply(int v)
{
    (void)v;
    eod_graphics_options_changed();
}

static const char *const k_car_vals[]    = { "0", "max", NULL };
static const char *const k_car_names[]   = { "Normal", "Full", NULL };
static const char *const k_reach_vals[]  = { "1", "2", "3", "4", NULL };
static const char *const k_reach_names[] = { "1x", "2x", "3x", "4x", NULL };

/* In EOD_XS_* order (settings.h). */
static const xbox_title_setting k_title[] = {
    { "game.skip_intro", RENV_EOD_SKIP_INTRO, NULL, NULL, "Skip intro",
      "Goes straight to the title at the start, without the logo films.",
      XS_PAGE_DISPLAY, 0, NULL,
      "No logo films at the start." },
    { "game.car_detail", RENV_EOD_CAR_DETAIL, k_car_vals, k_car_names, "Car detail",
      "Full: every car keeps its finest model, however far away it is.",
      XS_PAGE_GRAPHICS, 0, graphics_apply,
      "The finest model for every car." },
    { "game.shadow_reach", RENV_EOD_SHADOW_REACH, k_reach_vals, k_reach_names, "Shadow distance",
      "How far away shadows and tyre marks are still drawn.",
      XS_PAGE_GRAPHICS, 0, graphics_apply,
      "How far shadows are drawn." },
};

void eod_settings_init(const char *save_dir)
{
    char path[4096];

    snprintf(path, sizeof path, "%s/settings.toml", save_dir);
    setenv("RECOMP_SETTINGS", path, 0);
    xbox_SettingsAddTitle(k_title, (int)(sizeof k_title / sizeof k_title[0]));
    xbox_SettingsHide(XS_ONLINE_MODE);      /* a single-player game */
    xbox_SettingsHide(XS_ONLINE_REACTIONS);
    xbox_SettingsInit("eod-native");
}

void eod_settings_default(const char *name, const char *value)
{
    xbox_SettingsGameDefault(name, value);
}

void eod_settings_finish(void)
{
    xbox_SettingsFinish();
}

#else

void eod_settings_init(const char *save_dir) { (void)save_dir; }
void eod_settings_default(const char *name, const char *value) { (void)name; (void)value; }
void eod_settings_finish(void) { }

#endif
