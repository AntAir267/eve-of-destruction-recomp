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

/* No title keys yet. */
#define RECOMP_ENV_GAME_KEYS(X)

/* APU_DSP_ACK: DirectSound waits on the DSP's command doorbell; the runtime
 *   acknowledges it where it finds it (as MA2, same XDK DSOUND).
 * USB: the title's statically linked XAPI drives the MCPX OHCI registers
 *   itself, so a pad only exists with the emulated controller (as MA2). */
#define RECOMP_ENV_GAME_DEFAULTS(D) \
    D(APU_DSP_ACK, "auto") \
    D(USB, "1")

#endif
