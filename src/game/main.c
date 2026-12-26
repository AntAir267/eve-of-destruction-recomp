/**
 * Test Drive: Eve of Destruction - recompiled game entry point (Linux)
 *
 * The native program that hosts the recompiled game code, on AntBox (the
 * pinned copy named by ANTBOX_PIN). Boot order as MechAssault 2's, which is
 * the toolkit template's on a POSIX host:
 *
 *   1. load default.xbe
 *   2. map the Xbox address space (data sections at their original VAs)
 *   3. the emulated APU, USB host controllers, kernel, paths, kernel bridge
 *   4. guest stack, flat dispatch table, hang watchdog
 *   5. call the recompiled entry point
 *
 * XBE (xbe_parser):
 *   Title:       Test Drive: EOD (USA), Title ID 0x49470075
 *   Built:       2004-07-29, XDK 1.0.5849 (D3D8LTCG)
 *   Base addr:   0x00010000
 *   Entry point: 0x0016E78D
 *   Code:        .text 1.4 MB, plus XGRPH, DSOUND, WMADEC, XMV, D3D, XPP
 *                and DOLBY sections
 *   Kernel imports: 110
 *
 * Usage: eod [--game-dir DIR] [--save-dir DIR] [--headless]
 *   --game-dir  folder holding default.xbe and data/ (default: game)
 *   --save-dir  the Xbox hard disk's save folders
 *               (default: $XDG_DATA_HOME/eod-native/save)
 */

#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <ucontext.h>
#include <unistd.h>
#include <dlfcn.h>
#include <execinfo.h>

#include <xbox/xboxrecomp.h>
#include "settings.h"
#include "video/video_player.h"     /* xbox_HostWindowMain */
#include "usb/ohci.h"               /* xbox_OhciInit */
#include "platform/recomp_env.h"    /* recomp_env */
/* The takedawn branch's crash and hang reports: <save dir>/crash, with every
 * registered thread sampled when no frame has flipped for a while
 * (RECOMP_HANG_WATCHDOG, default 15 s). */
#if defined(__has_include)
#if __has_include("xbox_crash.h")
#include "xbox_crash.h"
#define EOD_HAVE_CRASH_REPORTS 1
#endif
#endif
/* The opt-in enhancements layer (CMakeLists.txt): enhance.toml beside the
 * executable. */
#if defined(EOD_HAVE_ENHANCE)
#include "enhance.h"                /* xbox_enhance_init */
#include "enhance_cfg.h"            /* enhance_cfg_report_unused */
#include "platform/recomp_exe_dir.h"
#endif
#include "platform/recomp_restart.h"   /* recomp_restart_init */

/* RECOMP_TLS is required: the runtime defines the guest registers
 * thread-local, and a plain extern resolves to the TLS template rather than
 * this thread's copy (wreckless found this the hard way). */
extern RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
extern RECOMP_TLS uint32_t g_ebx, g_esi, g_edi;
extern ptrdiff_t g_xbox_mem_offset;
extern volatile uint32_t g_icall_trace[16];
extern volatile uint32_t g_icall_trace_idx;

#define EOD_ENTRY_POINT     0x0016E78Du
#define EOD_GAME_DIR        "game"
/* D3D's global device pointer (XDK 5849 D3D8LTCG, in the D3D section's BSS)
 * [verified: disassembly; 118 references in the D3D section, among them
 * D3D_BlockOnTime at 0x001CE1C1 (below) and the field-count read at
 * 0x001C9260]. */
#define EOD_D3D_DEVICE_PTR  0x001DAC98u

extern void xbe_entry_point(void);
int recomp_dispatch_init(void);

typedef struct MCPXAPUState MCPXAPUState;
extern MCPXAPUState *mcpx_apu_init_standalone(uint8_t *ram_ptr);
extern MCPXAPUState *g_apu_state;

static char s_game_dir[PATH_MAX];
static char s_save_dir[PATH_MAX];
static char s_xbe_path[PATH_MAX + 16];

/* ── crash report ──────────────────────────────────────────── */

/* The guest's call chain: every lifted call pushes its guest return address
 * onto the guest stack, so scanning up from esp for values inside the code
 * sections recovers it (over-reports; these are FPO frames). */
static void print_guest_stack(void)
{
    const uint32_t *sp;
    int i, shown = 0;

    if (!g_xbox_mem_offset || !g_esp)
        return;
    sp = (const uint32_t *)((uintptr_t)g_xbox_mem_offset + g_esp);
    fprintf(stderr, "  guest stack (return addresses, innermost first):\n");
    for (i = 0; i < 256 && shown < 24; i++) {
        uint32_t v = sp[i];
        if (v > g_xbox_code_lo && v < g_xbox_code_hi) {
            fprintf(stderr, "    [esp+%-4d] 0x%08X\n", i * 4, v);
            shown++;
        }
    }
    if (!shown)
        fprintf(stderr, "    (no return addresses in range)\n");
    fprintf(stderr, "  recent ICALL targets:");
    for (i = 0; i < 16; i++)
        fprintf(stderr, " %08X", g_icall_trace[(g_icall_trace_idx + i) & 15]);
    fprintf(stderr, "\n");
}

static void on_fault(int sig, siginfo_t *si, void *ucv)
{
    ucontext_t *uc = ucv;
    uintptr_t fault = (uintptr_t)si->si_addr;
    void *rip = NULL;
    Dl_info di;

    /* Trapped hardware registers (APU, AC'97, USB OHCI): serviced, and the
     * program counter stepped past the access. */
    if ((sig == SIGSEGV || sig == SIGBUS) && xbox_PosixMmioFault(ucv, fault))
        return;

#if defined(__x86_64__)
    rip = (void *)(uintptr_t)uc->uc_mcontext.gregs[REG_RIP];
#endif
    fprintf(stderr, "\n[CRASH] signal %d at host pc %p, fault addr %p\n",
            sig, rip, si->si_addr);
    if (rip && dladdr(rip, &di) && di.dli_sname)
        fprintf(stderr, "  in %s+0x%lx\n", di.dli_sname,
                (unsigned long)((uintptr_t)rip - (uintptr_t)di.dli_saddr));
    fprintf(stderr, "  guest regs: eax=%08X ecx=%08X edx=%08X esp=%08X\n",
            g_eax, g_ecx, g_edx, g_esp);
    fprintf(stderr, "              ebx=%08X esi=%08X edi=%08X\n",
            g_ebx, g_esi, g_edi);
    if (g_xbox_mem_offset && fault >= (uintptr_t)g_xbox_mem_offset)
        fprintf(stderr, "  guest VA of fault: 0x%08llX\n",
                (unsigned long long)(fault - (uintptr_t)g_xbox_mem_offset));
    print_guest_stack();
    {
        void *bt[32];
        int n = backtrace(bt, 32);
        fprintf(stderr, "  host backtrace:\n");
        backtrace_symbols_fd(bt, n, 2);
    }
    fflush(stderr);
    signal(sig, SIG_DFL);
    raise(sig);
}

static void install_fault_handler(void)
{
    /* Its own stack: a guest stack overflow or a runaway copy can leave the
     * host stack unusable at exactly the moment the report is needed. */
    static uint8_t alt[256 * 1024];
    stack_t ss = { .ss_sp = alt, .ss_size = sizeof alt };
    struct sigaction sa;

    sigaltstack(&ss, NULL);
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
}

/* ── boot ──────────────────────────────────────────────────── */

static bool load_xbe(const char *path, void **out_data, size_t *out_size)
{
    FILE *f = fopen(path, "rb");
    long size;
    void *data;

    if (!f) {
        fprintf(stderr, "Cannot open XBE: %s (%s)\n", path, strerror(errno));
        return false;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0 || !(data = malloc((size_t)size))) {
        fclose(f);
        return false;
    }
    if (fread(data, 1, (size_t)size, f) != (size_t)size) {
        free(data);
        fclose(f);
        return false;
    }
    fclose(f);
    *out_data = data;
    *out_size = (size_t)size;
    return true;
}

static int boot_and_run(void)
{
    void *xbe_data = NULL;
    size_t xbe_size = 0;

    /* Here, not in main: the alternate signal stack belongs to the thread
     * that runs the guest (xbox_HostWindowMain may start a new one). */
    install_fault_handler();
#if defined(EOD_HAVE_CRASH_REPORTS)
    xbox_crash_init(s_save_dir);
    xbox_crash_thread_register("host-main");
#endif

    printf("=== Test Drive: Eve of Destruction - Static Recompilation ===\n");
    printf("game dir: %s\nsave dir: %s\n", s_game_dir, s_save_dir);

    if (!load_xbe(s_xbe_path, &xbe_data, &xbe_size))
        return 1;
    printf("XBE loaded: %zu bytes\n", xbe_size);

    if (!xbox_MemoryLayoutInit(xbe_data, xbe_size)) {
        fprintf(stderr, "Xbox memory layout init failed "
                        "(required VA range unavailable?)\n");
        free(xbe_data);
        return 1;
    }
    g_xbox_mem_offset = xbox_GetMemoryOffset();
    printf("Xbox memory mapped at host offset 0x%llX\n",
           (unsigned long long)g_xbox_mem_offset);

    /* The emulated APU walks Xbox physical RAM for voice buffers. Gated on
     * the variable that unmaps its registers: the two halves are useless
     * apart. Wreckless skipped its whole engine init when DirectSoundCreate
     * failed (docs/pipeline/06-debugging.md, "Runs, Never Draws a Frame"),
     * so this one matters for more than sound. */
    if (recomp_env(RENV_AC97_READY) && strcmp(recomp_env(RENV_AC97_READY), "0")) {
        g_apu_state = mcpx_apu_init_standalone((uint8_t *)xbox_GetMemoryBase());
        fprintf(stderr, "[BOOT] emulated APU %s\n",
                g_apu_state ? "up" : "FAILED to initialise");
    }

    /* XAPI is statically linked and drives the OHCI registers itself, so a
     * pad only exists if the host controllers do. */
    xbox_OhciInit();

    xbox_kernel_init();
    mkdir(s_save_dir, 0755);
    xbox_path_init(s_game_dir, s_save_dir);
    xbox_kernel_bridge_init();

    /* The GPU fence D3D waits on. D3D_BlockOnTime (0x001CE1C1) spins
     * until the GPU has consumed enough of the pushbuffer [verified:
     * disassembly, the same sequence as MA2's 0x0040F510]:
     *
     *     mov esi, [0x1DAC98]   ; the D3D device
     *     mov eax, [esi+0x30]   ; -> what the GPU has consumed
     *     mov ecx, [eax]
     *     mov eax, [esi+0x2C]   ;    what the title has submitted
     */
    xbox_Nv2aMirrorFence(EOD_D3D_DEVICE_PTR, 0x2Cu, 0x30u);

    /* The vblank field count at [device+0x1DE8] [verified: disassembly, read
     * at 0x001C9260 and 0x001D6EC6; that the vblank handler moves it is a
     * guess from MA2]. The runtime stops bumping it once the title moves it. */
    xbox_Nv2aFrameCounter(EOD_D3D_DEVICE_PTR, 0x1DE8u);

    /* D3D software methods (MA2: xbox_Nv2aSetSoftwareMethodHandler with an
     * adapter): this title's dispatcher and GPU ISR context are not found
     * yet (DESIGN.md, next steps). */

    g_esp = XBOX_STACK_TOP;

    if (!recomp_dispatch_init())
        fprintf(stderr, "[BOOT] flat dispatch unavailable; "
                        "indirect calls will use the binary search\n");

    /* From this thread: the guest registers it samples are thread-local.
     * Inert unless RECOMP_WATCHDOG_SECS is set. */
    xbox_WatchdogStart();
#if defined(EOD_HAVE_CRASH_REPORTS)
    xbox_crash_watchdog_start();
#endif

    printf("\nStarting game at entry point 0x%08X...\n", EOD_ENTRY_POINT);
    fflush(stdout);
    xbe_entry_point();

    printf("\nGame returned. Cleaning up...\n");
    xbox_kernel_shutdown();
    xbox_MemoryLayoutShutdown();
    free(xbe_data);
    return 0;
}

/* A runtime setting unless the environment already names one. */
void xbox_InputSetPlayers(int players);         /* input_map.h */

static void env_default(const char *name, const char *value)
{
    setenv(name, value, 0);
    eod_settings_default(name, value);
}

/* What this title needs from the runtime: what MA2 needed (same XDK),
 * until bring-up here confirms each (DESIGN.md). Set before anything in the runtime reads its settings. */
static void runtime_defaults(void)
{
    /* DirectSound checks the AC'97 codec and then drives the APU itself;
     * a failed probe skips the engine's whole init (Wreckless). */
    env_default("RECOMP_AC97_READY", "1");
    /* D3D's vblank interrupt: its handler moves the field count and
     * completes the flips. */
    env_default("RECOMP_VBLANK", "1");
    /* The NV2A pushbuffer executor: without it nothing is drawn. */
    env_default("RECOMP_PB_EXEC", "1");
    /* Launch data. At boot the game calls XGetLaunchInfo (sub_00158970); with
     * none it relaunches d:\default.xbe with launch data of its own and quick-
     * reboots (HalReturnToFirmware 2), and only a type-3 (title) page lets it
     * go on, its first 0x200 bytes taken as a command line [verified:
     * disassembly 0x00158970..0x001589F1, boot 2's log]. AntBox's restart
     * carries no launch data across, so until it does, RECOMP_CMDLINE gives
     * the game a type-3 page with an empty command line (one space). */
    env_default("RECOMP_CMDLINE", " ");
    /* Two emulated pads: the game has two-player split screen (strings
     * "player2"), so a second pad must be able to join [guess: how it claims
     * a slot is not yet looked at]. One player merges every controller into
     * the first. */
    env_default("RECOMP_USB_PADS", "2");
    xbox_InputSetPlayers(1);
    /* Name every call to an address the recompiler could only stub (MA2's
     * front end silently ran without menus from one). Each logs once. */
    env_default("RECOMP_TRACE", "stub");
#if defined(XBOXRECOMP_HAVE_VULKAN)
    /* The takedawn branch's Vulkan NV2A renderer; flips held to the
     * emulated vblank. */
    env_default("RECOMP_PB_BACKEND", "vulkan");
    env_default("RECOMP_FLIP_PACING", "vblank");
#endif
}

static void absolute(char *out, size_t n, const char *path)
{
    char cwd[PATH_MAX];

    if (path[0] == '/' || !getcwd(cwd, sizeof cwd))
        snprintf(out, n, "%s", path);
    else
        snprintf(out, n, "%s/%s", cwd, path);
}

/* The main menu's QUIT (pc_menu.c): as closing the window, the way the F1
 * menu's Quit game goes (AntBox overlay_ui.cpp, quit_now): settings written
 * by the caller, then SDL_QUIT for the window layer's ordinary end (pads
 * stopped, saves waited for, exit(0)). Headless there is no window loop to
 * take it. SDL_PushEvent is declared here (the event is a 56-byte union,
 * SDL_QUIT is 0x100) so this file needs no SDL headers. */
extern int SDL_PushEvent(void *event);
void eod_quit(const char *why)
{
    uint32_t ev[16];

    recomp_quit_request(why);
    if (!getenv("RECOMP_HEADLESS")) {
        memset(ev, 0, sizeof ev);
        ev[0] = 0x100u;
        if (SDL_PushEvent(ev) >= 0)
            return;
    }
    fflush(stderr);
    exit(0);
}

int main(int argc, char **argv)
{
    const char *game = EOD_GAME_DIR, *save = NULL;
    int i;

    /* First: the arguments and the environment as given, so a restart
     * starts the program as it was. */
    recomp_restart_init(argc, argv);
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--game-dir") && i + 1 < argc)
            game = argv[++i];
        else if (!strcmp(argv[i], "--save-dir") && i + 1 < argc)
            save = argv[++i];
        else if (!strcmp(argv[i], "--headless"))
            setenv("RECOMP_HEADLESS", "1", 1);
        else {
            fprintf(stderr, "usage: %s [--game-dir DIR] [--save-dir DIR] [--headless]\n",
                    argv[0]);
            return 2;
        }
    }
    absolute(s_game_dir, sizeof s_game_dir, game);
    if (save) {
        absolute(s_save_dir, sizeof s_save_dir, save);
    } else {
        const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
        if (xdg && *xdg)
            snprintf(s_save_dir, sizeof s_save_dir, "%s/eod-native/save", xdg);
        else
            snprintf(s_save_dir, sizeof s_save_dir, "%s/.local/share/eod-native/save",
                     home ? home : ".");
    }
    snprintf(s_xbe_path, sizeof s_xbe_path, "%s/default.xbe", s_game_dir);

    /* settings.toml beside the saves, under what the environment sets. */
    eod_settings_init(s_save_dir);
    runtime_defaults();
#if defined(EOD_HAVE_ENHANCE)
    /* After the defaults (the environment wins over the file, the file over
     * the stock values), before anything starts the guest or a backend. */
    xbox_enhance_init(recomp_exe_dir(), NULL);
    enhance_cfg_report_unused();
#endif
    eod_settings_finish();

    /* With RECOMP_FB_WINDOW set this opens the framebuffer window on the
     * main thread and runs the boot on a second one; otherwise it just
     * calls boot_and_run. */
    return xbox_HostWindowMain(boot_and_run);
}
