/*
 * recomp_env_game.h - Test Drive: Eve of Destruction's defaults for runtime
 * keys.
 *
 * Read by the runtime's recomp_env.h (RECOMP_ENV_HAVE_GAME_KEYS, set on the
 * recomp_env target in CMakeLists.txt). A default here applies when the
 * environment sets neither the key's new nor its old spelling.
 */
#ifndef EOD_RECOMP_ENV_GAME_H
#define EOD_RECOMP_ENV_GAME_H

#define RECOMP_ENV_GAME_KEYS(X) \
    X(EOD_SKIP_INTRO,   CONFIG, "EOD_SKIP_INTRO",   NULL, "1: no logo films at the start; 0 (default): as the console (game.skip_intro)") \
    X(EOD_CAR_DETAIL,   CONFIG, "EOD_CAR_DETAIL",   NULL, "max: every car keeps its finest model; 0 (default): as the console (game.car_detail)") \
    X(EOD_SHADOW_REACH, CONFIG, "EOD_SHADOW_REACH", NULL, "1 (default) to 4: how far shadows and tyre marks are drawn (game.shadow_reach)")

/* APU_DSP_ACK: DirectSound waits on the DSP's command doorbell; the runtime
 *   acknowledges it where it finds it (as MA2, same XDK DSOUND).
 * USB: the title's statically linked XAPI drives the MCPX OHCI registers
 *   itself, so a pad only exists with the emulated controller (as MA2). */
#define RECOMP_ENV_GAME_DEFAULTS(D) \
    D(APU_DSP_ACK, "auto") \
    D(USB, "1")

#endif
