/**
 * Hooks on the title's own functions: the generated body runs as sub_X_gen,
 * and calls, tail jumps and the dispatch entry reach the sub_X defined here
 * first. Found by the lifter's --exclude-manual scan of this file (regen.sh),
 * so a change to the set of wrapped functions needs a regeneration.
 *
 * For testing: race telemetry and a test driver (EOD_TELEMETRY,
 * EOD_AUTOPILOT), and the film trace (EOD_FILM_TRACE, EOD_FILM_SHOTS).
 * EOD_GAME_DRIVER lets the game's own AI drive the player's car.
 * Options, off by default: EOD_SKIP_INTRO, EOD_CAR_DETAIL, EOD_SHADOW_REACH
 * (from CharlieSteal's TDEOD-XBERecomp). With none of these set, every hook
 * only calls the game's own code.
 *
 * Direct3D_CreateDevice (0x001CDB80) was once wrapped to turn the game's 2x
 * multisampling off while AntBox couldn't draw antialiased surfaces; AntBox
 * b9abd638 can (DESIGN.md, bring-up log 9, 12 and 13).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

#include "recomp_types.h"
#include "platform/recomp_env.h"   /* the settings as they stand: getenv misses a change made in the menu */

/* ── What the race exposes [DESIGN.md, "Race telemetry"] ──────────────────
 *
 * Race context: [0x002223E8]; the player's car object at context + 0x2C
 * [verified: disassembly 0x00025190, the HUD's speed helper].
 * Car object: a 3x3 rotation at +0x00 (rows at +0x00, +0x0C, +0x18; the
 * third row is the forward direction [verified: its dot with the velocity's
 * direction is 1.0 in every moving dump]); position at +0x24 (y up);
 * velocity at +0x70; speed in m/s at +0x4C (the HUD shows it x 2.25 as MPH)
 * [verified: the logged speed follows the HUD's MPH].
 * The 14 cars of a race are one array, 0xBCC bytes apart, the player's the
 * last [verified: a heap scan for car-shaped objects, 2026-11-30: the
 * opponents at player - k x 0xBCC]. */
#define EOD_RACE_CTX      0x002223E8u
#define EOD_CTX_PLAYERCAR 0x2Cu
#define EOD_CAR_POS       0x24u
#define EOD_CAR_FWD       0x18u
#define EOD_CAR_RIGHT     0x00u
#define EOD_CAR_SPEED     0x4Cu
#define EOD_CAR_STRIDE    0xBCCu
#define EOD_CARS_MAX      16
/* Reverse is B [verified: 2026-11-30, LT alone, LT+X and LT+Y never
 * backed the car up; LT+B went to -4.5 m/s within a second]. */
#define EOD_TRAIL_MAX 4096

static int eod_opt(const char *name);

static double eod_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static float memf(uint32_t va)
{
    uint32_t r = MEM32(va);
    float f;
    memcpy(&f, &r, 4);
    return f;
}

/* Car-shaped: three unit rows. */
static int eod_carlike(uint32_t a)
{
    int r;
    if (a < 0x80000000u || a >= 0x84000000u)
        return 0;
    for (r = 0; r < 3; r++) {
        float x = memf(a + r * 12), y = memf(a + r * 12 + 4), z = memf(a + r * 12 + 8);
        float n = x * x + y * y + z * z;
        if (!(n > 0.98f && n < 1.02f))
            return 0;
    }
    return 1;
}

/* ── The test driver (EOD_AUTOPILOT=1) ───────────────────────────────────
 *
 * Each HUD update works out a throttle, a brake and a steering value; the
 * XInputGetState hook below writes them into what the game reads. It
 * follows the nearest opponent ahead, aiming where that car was a second
 * ago (on its line, in front of us), and backs out with the wheel the other
 * way (B, 3 s) when it has been under 5 mph for 2 s, and presses Back
 * (the game's reset onto the track) when backing up didn't help. The steering's
 * sign calibrates itself in the first frames of turning: the stick's sense
 * against the nose's swing toward the car's +0x00 row (logged once);
 * EOD_AP_SIGN=-1 sets the starting guess. */
static struct {
    int      on, sign;
    double   last_hud;                 /* the HUD ran recently: in a race */
    uint8_t  throttle, brake;
    int16_t  steer;
    /* the followed car's trail, a point every 0.1 s */
    int      lead;
    float    trail[16][3];
    int      trail_n;
    double   trail_t;
    double   slow_since, reverse_until;
    double   dist;                     /* metres driven */
    float    last[3];
    int      have_last;
    /* steering calibration: does a positive stick turn the nose toward the
     * +0x00 row? summed while moving with the wheel over */
    float    prev_f[3], prev_r[3];
    double   calib;
    int      calib_n, calibrated;
    double   start;                    /* first race frame */
    /* reverse: which control backs the car up (tried in turn, logged) */
    int      reversing;
    uint16_t buttons;
    double   back_until, last_unstick;   /* Back: the game's own reset */
    double   unstick_dist;
    /* where the opponents have driven: the course, a point per car every
     * 0.25 s */
    float    trail_all[EOD_TRAIL_MAX][5];  /* x, y, z, heading x, z */
    double   trail_all_when[EOD_TRAIL_MAX];
    int      trail_all_n, trail_all_head;
    double   trail_all_t;
} ap = { .lead = -1 };

static void eod_autopilot(uint32_t car, double now)
{
    uint32_t cars[EOD_CARS_MAX];
    int n = 0, i, best = -1;
    float p[3], f[3], r[3], bestd = 1e9f, speed;
    float aim[3];

    for (i = 0; i < 3; i++) {
        p[i] = memf(car + EOD_CAR_POS + i * 4);
        f[i] = memf(car + EOD_CAR_FWD + i * 4);
        r[i] = memf(car + EOD_CAR_RIGHT + i * 4);
    }
    speed = memf(car + EOD_CAR_SPEED) * 2.25f;          /* mph */
    if (ap.have_last) {
        float dx = p[0] - ap.last[0], dz = p[2] - ap.last[2];
        float step = sqrtf(dx * dx + dz * dz);
        if (step < 5.0f)                               /* not a respawn */
            ap.dist += step;
    }
    memcpy(ap.last, p, sizeof p);
    ap.have_last = 1;

    /* Calibrate: the first 0.6 s of the race (it starts rolling at about
     * 30 mph) the wheel is held right; the nose's swing toward the +0x00
     * row says which way a positive stick turns. */
    if (!ap.start)
        ap.start = now;
    if (!ap.calibrated) {
        if (ap.prev_f[0] + ap.prev_f[2] != 0.0f)
            ap.calib += (f[0] - ap.prev_f[0]) * ap.prev_r[0] + (f[2] - ap.prev_f[2]) * ap.prev_r[2];
        memcpy(ap.prev_f, f, sizeof f);
        memcpy(ap.prev_r, r, sizeof r);
        if (now - ap.start < 0.6) {
            ap.steer = 32767;
            ap.throttle = 255;
            ap.brake = 0;
            ap.buttons = 0;
            return;
        }
        ap.sign = ap.calib >= 0 ? 1 : -1;
        ap.calibrated = 1;
        fprintf(stderr, "[EOD] autopilot: steering sign %d (nose swing %g toward +0x00 with the stick right)\n",
                ap.sign, ap.calib);
    }
    memcpy(ap.prev_f, f, sizeof f);
    memcpy(ap.prev_r, r, sizeof r);

    /* The opponents: back from the player's car while they look like cars. */
    for (i = 1; i < EOD_CARS_MAX && eod_carlike(car - (uint32_t)i * EOD_CAR_STRIDE); i++)
        cars[n++] = car - (uint32_t)i * EOD_CAR_STRIDE;

    /* The nearest one ahead, 6 to 80 m away. */
    for (i = 0; i < n; i++) {
        float d[3], ahead, dist;
        int k;
        for (k = 0; k < 3; k++)
            d[k] = memf(cars[i] + EOD_CAR_POS + k * 4) - p[k];
        ahead = d[0] * f[0] + d[2] * f[2];
        dist = sqrtf(d[0] * d[0] + d[2] * d[2]);
        if (ahead > 0.3f * dist && dist > 6.0f && dist < 80.0f && dist < bestd) {
            bestd = dist;
            best = i;
        }
    }
    if (best != ap.lead) {
        ap.lead = best;
        ap.trail_n = 0;
    }
    if (best >= 0 && now - ap.trail_t >= 0.1) {
        int k;
        if (ap.trail_n == 16) {
            memmove(ap.trail[0], ap.trail[1], sizeof ap.trail[0] * 15);
            ap.trail_n = 15;
        }
        for (k = 0; k < 3; k++)
            ap.trail[ap.trail_n][k] = memf(cars[best] + EOD_CAR_POS + k * 4);
        ap.trail_n++;
        ap.trail_t = now;
    }

    /* The course: every opponent's position, every 0.25 s. */
    if (now - ap.trail_all_t >= 0.25) {
        int k, c;
        for (c = 0; c < n; c++) {
            for (k = 0; k < 3; k++)
                ap.trail_all[ap.trail_all_head][k] = memf(cars[c] + EOD_CAR_POS + k * 4);
            ap.trail_all[ap.trail_all_head][3] = memf(cars[c] + EOD_CAR_FWD);
            ap.trail_all[ap.trail_all_head][4] = memf(cars[c] + EOD_CAR_FWD + 8);
            ap.trail_all_when[ap.trail_all_head] = now;
            ap.trail_all_head = (ap.trail_all_head + 1) % EOD_TRAIL_MAX;
            if (ap.trail_all_n < EOD_TRAIL_MAX)
                ap.trail_all_n++;
        }
        ap.trail_all_t = now;
    }
    /* Aim: the course point nearest 15 m away in a 45-degree cone ahead;
     * else the leader's point of a second ago; else straight on. */
    {
        int k, found = 0;
        float bestq = 1e9f;
        for (k = 0; k < ap.trail_all_n; k++) {
            float dx = ap.trail_all[k][0] - p[0], dz = ap.trail_all[k][2] - p[2];
            float d = sqrtf(dx * dx + dz * dz), ahead = dx * f[0] + dz * f[2];
            float q = fabsf(d - 15.0f);
            float same = ap.trail_all[k][3] * f[0] + ap.trail_all[k][4] * f[2];
            if (now - ap.trail_all_when[k] > 20.0 || same < 0.5f)
                continue;      /* old, or a car going another way there */
            if (d > 6.0f && d < 40.0f && ahead > 0.7f * d && q < bestq) {
                bestq = q;
                memcpy(aim, ap.trail_all[k], 3 * sizeof(float));
                found = 1;
            }
        }
        if (!found && ap.trail_n > 0)
            memcpy(aim, ap.trail[ap.trail_n > 10 ? ap.trail_n - 10 : 0], sizeof aim);
        else if (!found) {
            aim[0] = p[0] + f[0] * 20.0f;
            aim[2] = p[2] + f[2] * 20.0f;
        }
    }
    {
        float dx = aim[0] - p[0], dz = aim[2] - p[2];
        float fwd = dx * f[0] + dz * f[2], lat = dx * r[0] + dz * r[2];
        float ang = atan2f(lat, fwd);
        float s = ang * 2.5f * (float)ap.sign;
        if (s > 1.0f) s = 1.0f;
        if (s < -1.0f) s = -1.0f;
        ap.steer = (int16_t)(s * 32767.0f);
        ap.throttle = 255;
        ap.brake = 0;
        /* Hard turns: ease off. */
        if (fabsf(ang) > 0.9f && speed > 35.0f)
            ap.throttle = 120;
    }

    /* Stuck (or grinding a wall): back up with the wheel the other way;
     * if that gained under 20 m in 10 s, press Back, the game's own "Get
     * back in the race!" reset [verified: its prompt, 2026-11-30 frames]. */
    if (speed < 5.0f) {
        if (!ap.slow_since)
            ap.slow_since = now;
    } else {
        ap.slow_since = 0;
    }
    ap.buttons = 0;
    ap.reversing = 0;
    if (ap.slow_since && now - ap.slow_since > 2.0 && now > ap.reverse_until + 1.0
            && now > ap.back_until + 3.0) {
        ap.slow_since = 0;
        if (ap.last_unstick && now - ap.last_unstick < 12.0 && ap.dist - ap.unstick_dist < 20.0) {
            ap.back_until = now + 1.0;
            fprintf(stderr, "[EOD] autopilot: still stuck at %.0f m, pressing Back\n", ap.dist);
        } else {
            ap.reverse_until = now + 3.0;
            fprintf(stderr, "[EOD] autopilot: stuck at %.0f m, backing up\n", ap.dist);
        }
        ap.last_unstick = now;
        ap.unstick_dist = ap.dist;
    }
    if (now < ap.back_until)
        ap.buttons = 0x0020;                 /* XINPUT_GAMEPAD_BACK */
    if (now < ap.reverse_until) {
        float v = memf(car + 0x70) * f[0] + memf(car + 0x78) * f[2];   /* forward speed, m/s */
        static double next_rev_log;
        ap.throttle = 0;
        ap.brake = 0;
        ap.reversing = 1;
        ap.steer = (int16_t)-ap.steer;
        if (now >= next_rev_log) {
            fprintf(stderr, "[EOD] autopilot: backing up, forward speed %.2f m/s\n", v);
            next_rev_log = now + 1.0;
        }
    }
}

/* ── The race HUD's update, 0x00025930 (thiscall, the HUD panel in ecx) ──
 *
 * Runs every race frame [verified: disassembly; its helper 0x00025190 eases
 * the shown speed toward the car's +0x4C]. The hook reads the race here.
 * EOD_TELEMETRY=1 logs "[EOD] t=<s> ... speed=<mph> dist=<m>" once a second;
 * =2 also dumps the car's first 0x200 bytes as floats every 5 s. */
extern void sub_00025930_gen(void);

/* EOD_GAME_DRIVER=1 (testing): the game's own racing AI drives the player's car. Every player car holds an
 * AIDriver beside its PlayerDriver, and the game has a byte that picks the AI [verified: disassembly 0x00068530,
 * read there only and never written]. Only events with an AIDriver (race kinds) can be driven this way: arena
 * events pair the player with a ParkDriver. */
#define EOD_AI_DRIVES_PLAYER 0x002BEF40u
#define EOD_RACERS           0x00287A60u   /* a race record per car, by the car's number */
#define EOD_CAR_NUMBER       0x1D8u
#define EOD_EVENT_KIND       0x0024B6B4u
#define EOD_KIND_ROAMING     0x08000226u   /* driving round the town between career events */
/* The drive to the track before a career event: until the player pulls up beside the waiting rival and answers the
 * challenge, every AI holds at 0 mph, the player's too, so the test driver does that part [verified: 0x00034820 gives
 * the AIs their speed by this phase; 0x000342B0 steps it; career run of 2026-12-24 stood still in phase 0]. */
#define EOD_EVENT_FLAGS      0x0024B680u   /* bit 10: the event starts with that drive */
#define EOD_ROAD_PHASE       0x00249A38u   /* 0 reach the rival, 1 the challenge (A takes it, B gives up), 2 countdown, 4 race, 5 result, 6 over */
#define EOD_ROAD_RIVAL       0x00249A28u   /* the rival's entry; its car number at +8 */
#define EOD_CARS_BY_NUMBER   0x002848C0u
static int game_driver, road_press_a;
static int eod_road_phase(void) { return (MEM32(EOD_EVENT_FLAGS) >> 10) & 1 ? (int)MEM32(EOD_ROAD_PHASE) : 6; }

static void eod_road_driver(uint32_t car, double now)
{
    static double next;
    uint32_t rival = MEM32(EOD_ROAD_RIVAL), to = rival && MEM32(rival + 8) < 20 ? MEM32(EOD_CARS_BY_NUMBER + MEM32(rival + 8) * 4) : 0;
    float want = 0, fwd = 0, lat = 0, s, speed = memf(car + EOD_CAR_SPEED);
    int phase = eod_road_phase();

    if (to && phase == 0) {
        float dx = memf(to + EOD_CAR_POS) - memf(car + EOD_CAR_POS), dz = memf(to + EOD_CAR_POS + 8) - memf(car + EOD_CAR_POS + 8);
        /* 3 m beside the rival */
        dx += 3.0f * memf(to + EOD_CAR_RIGHT) * (float)ap.sign; dz += 3.0f * memf(to + EOD_CAR_RIGHT + 8) * (float)ap.sign;
        fwd = dx * memf(car + EOD_CAR_FWD) + dz * memf(car + EOD_CAR_FWD + 8);
        lat = dx * memf(car + EOD_CAR_RIGHT) + dz * memf(car + EOD_CAR_RIGHT + 8);
        want = fwd > 60 ? 18.0f : fwd > 1 ? 2.0f + fwd * 0.2f : 0;
    }
    s = atan2f(lat, fwd > 5 ? fwd : 5) * 2.0f * (float)ap.sign;
    ap.steer = (int16_t)((s > 1 ? 1 : s < -1 ? -1 : s) * 32767.0f);
    ap.throttle = speed < want ? 200 : 0;
    ap.brake = speed > want + 1.0f ? 255 : 0;
    ap.buttons = 0; ap.reversing = 0;
    road_press_a = phase == 1 && now - floor(now) < 0.25;
    if (now >= next) {
        fprintf(stderr, "[EOD] road to the track: phase=%d rival %.0f m ahead, %.1f m aside, speed %.1f m/s\n", phase, fwd, lat, speed);
        next = now + 1.0;
    }
}
static int eod_kind_has_ai(void) { return (MEM32(EOD_EVENT_KIND) >> 8) & 1; }   /* [verified: 0x00067A70 tests ah,1] */

void sub_00025930(void)
{
    static int level = -1;
    static double t0, next, next_dump;

    if (level < 0) {
        const char *e = getenv("EOD_TELEMETRY"), *a = getenv("EOD_AUTOPILOT");
        const char *sg = getenv("EOD_AP_SIGN");
        level = e ? atoi(e) : 0;
        ap.on = a && *a && *a != '0';
        game_driver = eod_opt("EOD_GAME_DRIVER");
        ap.sign = sg && atoi(sg) < 0 ? -1 : 1;
    }
    if (level > 0 || ap.on || game_driver) {
        uint32_t ctx = MEM32(EOD_RACE_CTX);
        uint32_t car = ctx ? MEM32(ctx + EOD_CTX_PLAYERCAR) : 0;
        double now = eod_now();

        if (!t0)
            t0 = now;
        if (game_driver) {      /* arena events have no AIDriver for the player: our own test driver there */
            int road = eod_kind_has_ai() && eod_road_phase() < 2;
            road_press_a = 0;
            MEM8(EOD_AI_DRIVES_PLAYER) = eod_kind_has_ai() && !road;
            ap.on = road || (!eod_kind_has_ai() && MEM32(EOD_EVENT_KIND) != EOD_KIND_ROAMING);
            if (road && car && eod_carlike(car)) eod_road_driver(car, now);
        }
        if (car && eod_carlike(car)) {
            uint32_t rec = MEM32(car + EOD_CAR_NUMBER) < 64 ? MEM32(EOD_RACERS + MEM32(car + EOD_CAR_NUMBER) * 4) : 0;
            ap.last_hud = now;
            if (level > 0 && now >= next && rec) {
                static double way; static float lx, lz; static uint32_t of;
                float x = memf(car + EOD_CAR_POS), z = memf(car + EOD_CAR_POS + 8);
                if (of == car) way += hypotf(x - lx, z - lz);
                lx = x; lz = z; of = car;
                fprintf(stderr, "[EOD] race kind=0x%X session=%u clock=%.1f no=%u way=%.0f r14=%d r18=%d r20=%d r24=%g r2c=%d r34=%d"
                        " r38=%d r50=%d r54=%d r68=%d r6c=%d r8c=%08X", MEM32(EOD_EVENT_KIND), MEM32(ctx + 4), memf(ctx + 0x10),
                        MEM32(car + EOD_CAR_NUMBER), way, MEM32(rec + 0x14), MEM32(rec + 0x18), MEM32(rec + 0x20), memf(rec + 0x24),
                        MEM32(rec + 0x2C), MEM32(rec + 0x34), MEM32(rec + 0x38), MEM32(rec + 0x50), MEM32(rec + 0x54),
                        MEM32(rec + 0x68), MEM32(rec + 0x6C), MEM32(rec + 0x8C));
                {   /* what the HUD goes by for this player, and everyone's laps and places */
                    uint32_t me = MEM32(ctx + 0x30), k, o;
                    fprintf(stderr, " road=%d state=%d stuck=%d hud", eod_road_phase(), me ? MEM32(me + 0x50) : -1, me ? MEM32(me + 0x6C) : -1);
                    for (k = 0; me && k < 0x50; k += 4) fprintf(stderr, " %X", MEM32(me + k));
                    fprintf(stderr, " all");
                    for (k = 0; k < 20; k++)
                        if ((o = MEM32(EOD_RACERS + k * 4)) != 0) fprintf(stderr, " %d/%d", MEM32(o + 0x34), MEM32(o + 0x38));
                    fprintf(stderr, "\n");
                }
            }
            if (ap.on && !(game_driver && eod_kind_has_ai()))
                eod_autopilot(car, now);
            if (level > 0 && now >= next) {
                fprintf(stderr, "[EOD] t=%.1f car=0x%08X speed=%.1f mph dist=%.0f m"
                        " steer=%d thr=%u brk=%u lead=%d\n",
                        now - t0, car, memf(car + EOD_CAR_SPEED) * 2.25f, ap.dist,
                        ap.steer, ap.throttle, ap.brake, ap.lead);
                next = now + 1.0;
            }
            if (level > 1 && now >= next_dump) {
                uint32_t i;
                fprintf(stderr, "[EOD] car dump t=%.1f:", now - t0);
                for (i = 0; i < 0x200; i += 4) {
                    if ((i & 0x1F) == 0)
                        fprintf(stderr, "\n[EOD]  +%03X:", i);
                    fprintf(stderr, " %g", memf(car + i));
                }
                fprintf(stderr, "\n");
                next_dump = now + 5.0;
            }
        }
    }
    sub_00025930_gen();
}

/* ── XInputGetState, 0x001DCC92 (XPP; stdcall, handle and state) ─────────
 *
 * Raises IRQL, returns 0x48F (not connected) for a removed device, else
 * copies the packet number and the report into the state [verified:
 * disassembly 0x001DCC92..0x001DCD02; that it is XInputGetState is a guess
 * from the XDK's shape]. XINPUT_STATE: packet number, then XINPUT_GAMEPAD:
 * buttons (+4), analog buttons A B X Y black white LT RT (+6..+0xD), left
 * stick X, Y (+0xE, +0x10), right stick (+0x12, +0x14).
 * With EOD_AUTOPILOT, during a race the driver's throttle (RT), brake (LT)
 * and steering (left stick X) replace what the pad says. */
static int vol_trace = -1;
static void vol_log(const char *why);
extern void sub_001DCC92_gen(void);

void sub_001DCC92(void)
{
    uint32_t state = MEM32(g_esp + 8);  /* [esp] is the return address */

    static unsigned calls;
    static double next_log;
    uint32_t handle = MEM32(g_esp + 4);
    int wrote = 0;

    sub_001DCC92_gen();
    if (vol_trace < 0)
        vol_trace = eod_opt("EOD_VOLUME_TRACE");
    if (vol_trace)
        vol_log("poll");
    if (ap.on && g_eax == 0 && state && eod_now() - ap.last_hud < 0.5) {
        MEM8(state + 4 + 2 + 6) = ap.brake;     /* LT */
        MEM8(state + 4 + 2 + 7) = ap.throttle;  /* RT */
        MEM16(state + 4 + 0xA) = (uint16_t)ap.steer;
        MEM8(state + 4 + 2 + 1) = ap.reversing ? 255 : 0;   /* B */
        if (road_press_a) MEM8(state + 4 + 2 + 0) = 255;    /* A */
        /* Start (0x0010) is swallowed while the driver drives: a scripted
         * press meant for the menus would pause the race. */
        MEM16(state + 4) = (uint16_t)((MEM16(state + 4) & ~0x0010u) | ap.buttons);
        wrote = 1;
    }
    /* The game's AI is driving: a Start meant for the results screens would pause the race. */
    if (game_driver && eod_kind_has_ai() && g_eax == 0 && state && eod_now() - ap.last_hud < 0.5)
        MEM16(state + 4) &= (uint16_t)~0x0010u;
    calls++;
    if (ap.on && getenv("EOD_AP_DEBUG") && eod_now() >= next_log) {
        fprintf(stderr, "[EOD] XInputGetState #%u handle=0x%08X rc=0x%X wrote=%d"
                " btn=%04X lt=%u rt=%u lx=%d\n", calls, handle, g_eax, wrote,
                MEM16(state + 4), MEM8(state + 0xC), MEM8(state + 0xD),
                (int16_t)MEM16(state + 0xE));
        next_log = eod_now() + 2.0;
    }
}

/* ── Films (XMV on the video overlay), traced for testing ─────────────────
 *
 * EOD_FILM_TRACE=1 logs "[EOD] film:" lines; EOD_FILM_SHOTS=PREFIX,MS also
 * grabs the shown picture (the D3D frame with the overlay composited, as
 * AntBox's frame dumps do) every MS milliseconds into PREFIX<n>.bmp, since
 * films play with no D3D flips and flip-timed dumps miss them. Addresses
 * from CharlieSteal's TDEOD-XBERecomp (src/game/hooks.cpp, read 2026-12-10;
 * DESIGN.md) [guess until these traces confirm each]:
 *   0x0010B490  plays one film; the boot calls return to 0x114D7 (logos)
 *               and 0x114E4 (a random event clip)
 *   0x001A198F  the picture clock; its call at 0x1A10B6 (returns 0x1A10BB)
 *               compares the queued time at [ebp-0x10] unsigned, so a
 *               negative time would stall the film
 *   0x001D6CE0  D3D UpdateOverlay (stdcall, 5 args); stores the field count
 *               (device +0x1DE8) at device +0x2410
 *   0x001D6E50  D3D EnableOverlay (stdcall, 1 arg)
 *   0x001D6EC0  D3D GetOverlayUpdateStatus: device +0x2410 != +0x1DE8 */
#define EOD_DEVICE 0x001DAC98u

/* An option from the environment, read once per name: set and not "0".
 * Stand-in until the options live in the game's own menu (POLISH-SPEC). */
static int eod_opt(const char *name)
{
    const char *e = getenv(name);
    return e && *e && strcmp(e, "0") != 0;
}

int nv2a_pb_capture_frame(const char *path, unsigned timeout_ms);

static int film_trace = -1;
static double film_t0;
static unsigned film_updates, film_negative;

int nv2a_pb_dump_frame(const char *path);

/* During a film there are no D3D flips, so the timed grabber's requests
 * (served by the push-buffer executor) time out. Grab from the film's own
 * UpdateOverlay calls instead: every 30th, and the last one before a stop. */
static void film_dump(const char *tag, unsigned n)
{
    const char *e = getenv("EOD_FILM_SHOTS"), *comma;
    char path[480];
    if (!e || !*e)
        return;
    comma = strchr(e, ',');
    snprintf(path, sizeof path, "%.*sfilm-%s-%04u.bmp",
             comma ? (int)(comma - e) : (int)strlen(e), e, tag, n);
    if (nv2a_pb_dump_frame(path))
        fprintf(stderr, "[EOD] film dump %s #%u at t=%.2f\n", tag, n, eod_now() - film_t0);
}
static char film_tag[16] = "boot";

static int film_on(void)
{
    if (film_trace < 0) {
        const char *e = getenv("EOD_FILM_TRACE");
        film_trace = e && *e && *e != '0';
        film_t0 = eod_now();
    }
    return film_trace;
}

static void film_counts(uint32_t *field, uint32_t *stamp)
{
    uint32_t dev = MEM32(EOD_DEVICE);
    *field = dev ? MEM32(dev + 0x1DE8) : 0;
    *stamp = dev ? MEM32(dev + 0x2410) : 0;
}

#include <pthread.h>
static void *film_shots(void *arg)
{
    const char *spec = (const char *)arg, *comma = strchr(spec, ',');
    unsigned every = comma ? (unsigned)atoi(comma + 1) : 500, n = 0;
    char prefix[400], path[480];
    snprintf(prefix, sizeof prefix, "%.*s", comma ? (int)(comma - spec) : (int)strlen(spec), spec);
    if (every < 50) every = 50;
    for (;;) {
        struct timespec ts = { every / 1000, (long)(every % 1000) * 1000000L };
        nanosleep(&ts, NULL);
        snprintf(path, sizeof path, "%s%04u.bmp", prefix, n);
        if (nv2a_pb_capture_frame(path, 2000))
            fprintf(stderr, "[EOD] film shot %u at t=%.2f: %s\n", n, eod_now() - film_t0, path);
        n++;
    }
    return NULL;
}

static void film_shots_start(void)
{
    static int started;
    const char *e = getenv("EOD_FILM_SHOTS");
    pthread_t t;
    if (started || !e || !*e)
        return;
    started = 1;
    film_on();
    if (pthread_create(&t, NULL, film_shots, (void *)e) == 0)
        pthread_detach(t);
}

extern void sub_0010B490_gen(void);
void sub_0010B490(void)
{
    uint32_t back = MEM32(g_esp), f, s;
    double t;
    film_shots_start();
    if ((back == 0x000114D7u || back == 0x000114E4u) && eod_opt("EOD_SKIP_INTRO")) {
        /* Skip intro: the boot's two films (logos, then a random clip)
         * return 1 at once, as CharlieSteal's port does. cdecl: just ret. */
        fprintf(stderr, "[EOD] option skip intro: boot film from 0x%08X skipped\n", back);
        g_eax = 1;
        g_esp += 4;
        return;
    }
    if (!film_on()) {
        sub_0010B490_gen();
        return;
    }
    t = eod_now() - film_t0;
    film_counts(&f, &s);
    fprintf(stderr, "[EOD] film: play from 0x%08X at t=%.2f (args %08X %08X %08X; field %u)\n",
            back, t, MEM32(g_esp + 4), MEM32(g_esp + 8), MEM32(g_esp + 12), f);
    film_updates = 0;
    snprintf(film_tag, sizeof film_tag, "%06X", back);
    sub_0010B490_gen();
    film_counts(&f, &s);
    fprintf(stderr, "[EOD] film: play from 0x%08X returned %u after %.2f s, %u overlay updates "
            "(field %u, stamp %u)\n", back, g_eax, eod_now() - film_t0 - t, film_updates, f, s);
}

extern void sub_001A198F_gen(void);
void sub_001A198F(void)
{
    uint32_t back = MEM32(g_esp), frame = g_ebp;
    int32_t queued = back == 0x001A10BBu ? (int32_t)MEM32(frame - 0x10) : 0;
    sub_001A198F_gen();
    if (back == 0x001A10BBu && queued < 0 && film_on() && film_negative++ < 20)
        fprintf(stderr, "[EOD] film: negative queued time %d at clock %u (t=%.2f)\n",
                queued, g_eax, eod_now() - film_t0);
}

extern void sub_001D6CE0_gen(void);
void sub_001D6CE0(void)
{
    uint32_t f, s, src = MEM32(g_esp + 8), dst = MEM32(g_esp + 12);
    sub_001D6CE0_gen();
    film_updates++;
    if (film_updates % 30 == 1)
        film_dump(film_tag, film_updates);
    if (film_on() && (film_updates <= 3 || film_updates % 300 == 0)) {
        film_counts(&f, &s);
        fprintf(stderr, "[EOD] film: UpdateOverlay #%u t=%.2f field %u stamp %u src %ux%u dst %ux%u\n",
                film_updates, eod_now() - film_t0, f, s,
                src ? MEM32(src + 8) - MEM32(src) : 0, src ? MEM32(src + 12) - MEM32(src + 4) : 0,
                dst ? MEM32(dst + 8) - MEM32(dst) : 0, dst ? MEM32(dst + 12) - MEM32(dst + 4) : 0);
    }
}

extern void sub_001D6E50_gen(void);
void sub_001D6E50(void)
{
    uint32_t arg = MEM32(g_esp + 4), f, s;
    if (film_updates)
        film_dump(film_tag, film_updates);      /* the film's last picture */
    sub_001D6E50_gen();
    if (film_on()) {
        film_counts(&f, &s);
        fprintf(stderr, "[EOD] film: EnableOverlay(%u) t=%.2f after %u updates (field %u stamp %u)\n",
                arg, eod_now() - film_t0, film_updates, f, s);
    }
}

/* ── Graphics options, from CharlieSteal's TDEOD-XBERecomp ────────────────
 * (src/game/hooks.cpp, read 2026-12-10; credited in DESIGN.md and README).
 * All off by default: the original look.
 *
 * EOD_CAR_DETAIL=max: every car keeps its finest model.
 *   0x0009F870 (thiscall, ecx = car) picks the body mesh into car +0x4C8;
 *   car +0x4CC is the finest index that was loaded and [car +0x1A4] the
 *   mesh count [verified: our generated code reads and writes exactly these].
 *   0x000A3420 returns a part's LOD bucket (0 nearest; negative: no table).
 * EOD_SHADOW_REACH=2..4: blob shadows and track decals fade over 2-4 times
 *   the distance. 0x0009AE20 (reached through 0x0009B010 and 0x0009B110,
 *   [verified: tail jumps]) and 0x00111F20 [verified: reads 0x218674] fade
 *   with (distance - radius) x [0x218674] = 0.2; that pool constant is shared,
 *   so it is changed only for these calls. Car stencil shadows don't use it. */
static int car_detail = -1;
static float shadow_reach = -1;

/* The menu changed one of the two (settings.c): read them again. */
void eod_graphics_options_changed(void)
{
    car_detail = -1;
    shadow_reach = -1;
}

extern void sub_0009F870_gen(void);
void sub_0009F870(void)
{
    uint32_t car = g_ecx, finest, count_at;
    sub_0009F870_gen();
    if (car_detail < 0) {
        const char *e = recomp_env(RENV_EOD_CAR_DETAIL);
        car_detail = e && !strcmp(e, "max");
    }
    if (!car_detail || !car)
        return;
    finest = MEM32(car + 0x4CC);
    count_at = MEM32(car + 0x1A4);
    if (count_at && finest < MEM32(count_at)) {
        static unsigned changed;
        if (MEM32(car + 0x4C8) != finest && changed++ < 3)
            fprintf(stderr, "[EOD] option car detail: car 0x%08X mesh %u -> %u\n",
                    car, MEM32(car + 0x4C8), finest);
        MEM32(car + 0x4C8) = finest;
    }
}

extern void sub_000A3420_gen(void);
void sub_000A3420(void)
{
    sub_000A3420_gen();
    if (car_detail > 0 && (int32_t)g_eax > 0)
        g_eax = 0;
}

#define EOD_SHADOW_FADE 0x00218674u
static void shadow_call(void (*fn)(void))
{
    float saved;
    if (shadow_reach < 0) {
        const char *e = recomp_env(RENV_EOD_SHADOW_REACH);
        shadow_reach = e ? (float)atof(e) : 1.0f;
        if (shadow_reach < 1.0f) shadow_reach = 1.0f;
        if (shadow_reach > 4.0f) shadow_reach = 4.0f;
    }
    if (shadow_reach == 1.0f) {
        fn();
        return;
    }
    saved = MEMF(EOD_SHADOW_FADE);
    {
        static int logged;
        if (!logged++)
            fprintf(stderr, "[EOD] option shadow reach x%.1f: fade %.3f -> %.3f\n",
                    shadow_reach, saved, 0.2f / shadow_reach);
    }
    MEMF(EOD_SHADOW_FADE) = 0.2f / shadow_reach;
    fn();
    MEMF(EOD_SHADOW_FADE) = saved;
}

extern void sub_0009B010_gen(void);
void sub_0009B010(void) { shadow_call(sub_0009B010_gen); }
extern void sub_0009B110_gen(void);
void sub_0009B110(void) { shadow_call(sub_0009B110_gen); }
extern void sub_00111F20_gen(void);
void sub_00111F20(void) { shadow_call(sub_00111F20_gen); }

/* ── Saved volumes, traced for testing (EOD_VOLUME_TRACE=1) ───────────────
 * CharlieSteal's port says the game loads the saved volumes into the menu's
 * sliders but never into the voices, so the sound stays at the defaults
 * until a slider is touched [guess until shown here].
 *   0x000FFEE0  loads the settings from the save into the slider globals:
 *               0x290D80 music on (byte), 0x290D84 music, 0x290D78 announcer
 *               ("spotter"), 0x290D7C [verified: our generated code: each is
 *               read through the save lookup 0x32580, defaults 1.0 / 1]
 *   0x0021E924  the live music level, 0x0021E934 the live effects level,
 *   0x00290D98  the effects slider [guess: CharlieSteal]
 * Logged at the load and whenever one of them changes (polled from the
 * controller read, which runs every frame). LOAD on the main menu does not
 * call 0xFFEE0 [verified: trace, 2026-12-10]; OPTIONS does, on opening. */
static uint32_t vol_last[6];

static void vol_log(const char *why)
{
    static const uint32_t va[6] = { 0x290D80u, 0x290D84u, 0x290D78u, 0x290D98u,
                                    0x21E924u, 0x21E934u };
    uint32_t now[6];
    int i, changed = 0;
    if (vol_trace <= 0)
        return;
    for (i = 0; i < 6; i++) {
        now[i] = i == 0 ? MEM8(va[i]) : MEM32(va[i]);
        changed |= now[i] != vol_last[i];
    }
    if (!changed && strcmp(why, "poll") == 0)
        return;
    memcpy(vol_last, now, sizeof now);
    fprintf(stderr, "[EOD] volume %s t=%.2f: music on %u, music %.3f, announcer %.3f, effects %.3f;"
            " live music %.3f, live effects %.3f\n", why, eod_now() - film_t0, now[0],
            MEMF(0x290D84u), MEMF(0x290D78u), MEMF(0x290D98u), MEMF(0x21E924u), MEMF(0x21E934u));
}

extern void sub_000FFEE0_gen(void);
void sub_000FFEE0(void)
{
    if (vol_trace < 0)
        vol_trace = eod_opt("EOD_VOLUME_TRACE");
    (void)film_on();    /* starts the clock the trace's times count from */
    sub_000FFEE0_gen();
    vol_log("loaded from save");
}

/* ── Viewports, traced for testing (EOD_VIEWPORT_TRACE=1) ─────────────────
 * 0x001C8DD0 D3DDevice_SetViewport (stdcall, one D3DVIEWPORT8*: X, Y,
 * Width, Height as DWORDs, then MinZ, MaxZ floats) [guess: CharlieSteal's
 * name; checked by this trace]. Each distinct viewport is logged once,
 * up to 64, to see how the 16:9 menus are placed (DESIGN.md, Widescreen). */
extern void sub_001C8DD0_gen(void);
void sub_001C8DD0(void)
{
    static int on = -1;
    static uint32_t seen[64][4];
    static unsigned n;
    uint32_t vp = MEM32(g_esp + 4), v[4];
    unsigned i;
    if (on < 0)
        on = eod_opt("EOD_VIEWPORT_TRACE");
    if (on && vp && n < 64) {
        for (i = 0; i < 4; i++)
            v[i] = MEM32(vp + i * 4);
        for (i = 0; i < n && memcmp(seen[i], v, sizeof v); i++)
            ;
        if (i == n) {
            memcpy(seen[n++], v, sizeof v);
            fprintf(stderr, "[EOD] viewport #%u: x %u y %u w %u h %u z %.2f..%.2f (from 0x%08X)\n",
                    n, v[0], v[1], v[2], v[3], MEMF(vp + 16), MEMF(vp + 20), MEM32(g_esp));
        }
    }
    sub_001C8DD0_gen();
}

/* ── 2D camera callers, traced for testing (EOD_CAM_TRACE=1) ───────────────
 * 0x131BD0 and 0x131920 set up the game's 2D camera (0x131920 divides its
 * x by the 16:9 scale 0x2211E0 unless 0x2972A4 is set); 0x131FA0 sets the
 * projection from a field of view and the same scale [verified: generated
 * code, 2026-12-11]. Each distinct (function, caller) pair is logged once
 * per state of the skip flag, with its time, to find which screen draws the event panel without them
 * (DESIGN.md, Widescreen). */
static void cam_log(const char *fn)
{
    static int on = -1;
    static struct { const char *fn; uint32_t ret; uint8_t skip; } seen[256];
    static unsigned n;
    uint32_t ret = MEM32(g_esp);
    unsigned i;
    if (on < 0)
        on = eod_opt("EOD_CAM_TRACE");
    if (!on || n >= 256)
        return;
    for (i = 0; i < n; i++)
        if (seen[i].fn == fn && seen[i].ret == ret && seen[i].skip == MEM8(0x2972A4))
            return;
    seen[n].fn = fn;
    seen[n].skip = MEM8(0x2972A4);
    seen[n++].ret = ret;
    fprintf(stderr, "[EOD] cam %s from 0x%08X at t=%.2f (skip-scale %u, scale %.3f)\n",
            fn, ret, eod_now(), MEM8(0x2972A4), MEMF(0x2211E0));
}
extern void sub_00131BD0_gen(void);
void sub_00131BD0(void) { cam_log("2d-begin 131BD0"); sub_00131BD0_gen(); }
extern void sub_00131920_gen(void);
void sub_00131920(void) { cam_log("2d-camera 131920"); sub_00131920_gen(); }
extern void sub_00131FA0_gen(void);
void sub_00131FA0(void) { cam_log("projection 131FA0"); sub_00131FA0_gen(); }
extern void sub_00132270_gen(void);
void sub_00132270(void) { cam_log("pillarbox 132270"); sub_00132270_gen(); }

/* ── Shader matrices, traced for testing (EOD_VSC_TRACE=1) ────────────────
 * 0x1CA540 D3DDevice_SetVertexShaderConstant4 (ecx = register, edx = 16
 * floats; register args) [verified: generated code]. Logged once per call
 * path (register plus the code addresses found on the guest stack), with
 * the matrix's x scale m[0], y scale m[5] and x offset m[3], to find the 2D
 * path that ignores the 16:9 scale (DESIGN.md, Widescreen). */
extern void sub_001CA540_gen(void);
void sub_001CA540(void)
{
    static int on = -1;
    static uint32_t seen[256][7];
    static unsigned n;
    uint32_t reg = g_ecx, m = g_edx, key[7] = {0};
    unsigned i, k, found = 0;
    if (on < 0)
        on = eod_opt("EOD_VSC_TRACE");
    if (on && m && n < 256) {
        key[0] = reg;
        for (k = 0; k < 64 && found < 6; k++) {
            uint32_t v = MEM32(g_esp + k * 4);
            if (v >= 0x11000 && v < 0x1E0000)
                key[1 + found++] = v;
        }
        for (i = 0; i < n && memcmp(seen[i], key, sizeof key); i++)
            ;
        if (i == n) {
            memcpy(seen[n++], key, sizeof key);
            fprintf(stderr, "[EOD] vsc c%u m00 %.5f m11 %.5f m03 %.3f at t=%.2f; stack %06X %06X %06X %06X %06X %06X\n",
                    reg, MEMF(m), MEMF(m + 20), MEMF(m + 12), eod_now(),
                    key[1], key[2], key[3], key[4], key[5], key[6]);
        }
    }
    {   /* EOD_VSC_SQUEEZE=1 (testing only): halve the x row of every matrix
         * uploaded here, to see which drawings go through these matrices. */
        static int sq = -1;
        if (sq < 0)
            sq = eod_opt("EOD_VSC_SQUEEZE");
        if (sq && m) {
            uint32_t keep[4];
            for (i = 0; i < 4; i++) {
                keep[i] = MEM32(m + i * 4);
                MEMF(m + i * 4) = MEMF(m + i * 4) * 0.5f;
            }
            sub_001CA540_gen();
            for (i = 0; i < 4; i++)
                MEM32(m + i * 4) = keep[i];
            return;
        }
    }
    sub_001CA540_gen();
}

/* The other two constant uploads, traced the same way (EOD_VSC_TRACE=1):
 * 0x1CA4E0 SetVertexShaderConstant1 (ecx register, edx 4 floats) and
 * 0x1CA5F0 SetVertexShaderConstantNotInlineFast (ecx register, edx data,
 * [esp+4] count of 4-float constants) [verified: generated code]. */
static void vsc_log(const char *fn, uint32_t reg, uint32_t m, uint32_t count)
{
    static int on = -1;
    static uint32_t seen[256][8];
    static unsigned n;
    uint32_t key[8] = {0};
    unsigned i, k, found = 0;
    if (on < 0)
        on = eod_opt("EOD_VSC_TRACE");
    if (!on || !m || n >= 256)
        return;
    key[0] = reg;
    key[1] = count;
    for (k = 0; k < 64 && found < 6; k++) {
        uint32_t v = MEM32(g_esp + k * 4);
        if (v >= 0x11000 && v < 0x1E0000)
            key[2 + found++] = v;
    }
    for (i = 0; i < n && memcmp(seen[i], key, sizeof key); i++)
        ;
    if (i < n)
        return;
    memcpy(seen[n++], key, sizeof key);
    fprintf(stderr, "[EOD] %s c%u x%u: %.5f %.5f %.5f %.5f at t=%.2f; stack %06X %06X %06X %06X %06X %06X\n",
            fn, reg, count, MEMF(m), MEMF(m + 4), MEMF(m + 8), MEMF(m + 12), eod_now(),
            key[2], key[3], key[4], key[5], key[6], key[7]);
}
extern void sub_001CA4E0_gen(void);
void sub_001CA4E0(void) { vsc_log("vsc1", g_ecx, g_edx, 1); sub_001CA4E0_gen(); }
extern void sub_001CA5F0_gen(void);
void sub_001CA5F0(void) { vsc_log("vscN", g_ecx, g_edx, MEM32(g_esp + 4)); sub_001CA5F0_gen(); }

/* EOD_DRAW_TRACE=1 (testing only): one log line per distinct caller of the two
 * user-pointer draws, with the vertex count, stride and the x range of the first
 * vertices as floats, to find which game code draws the pre-race panel in 16:9
 * (DESIGN.md, Widescreen). 0x1CD3E0 DrawVerticesUP (type, count, data, stride) and
 * 0x1CD590 DrawIndexedVerticesUP (type, count, indices, data, stride) [guess: XDK
 * signatures; the stack layout is checked by the logged values]. */
static void draw_log(const char *fn, uint32_t data, uint32_t stride, uint32_t count)
{
    static int on = -1;
    static uint32_t seen[512][2];
    static unsigned n;
    uint32_t ret = MEM32(g_esp), i, lim;
    float minx = 1e30f, maxx = -1e30f;
    if (on < 0)
        on = eod_opt("EOD_DRAW_TRACE");
    if (!on || n >= 512 || !data || stride < 8 || stride > 128)
        return;
    for (i = 0; i < n && !(seen[i][0] == ret && seen[i][1] == stride); i++)
        ;
    if (i < n)
        return;
    seen[n][0] = ret;
    seen[n++][1] = stride;
    lim = count < 16 ? count : 16;
    for (i = 0; i < lim; i++) {
        float x = MEMF(data + i * stride);
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
    }
    fprintf(stderr, "[EOD] draw %s ret %06X type %u count %u stride %u x %.1f..%.1f first %.1f %.1f %.3f %.3f at t=%.2f\n",
            fn, ret, MEM32(g_esp + 4), count, stride, minx, maxx,
            MEMF(data), MEMF(data + 4), MEMF(data + 8), MEMF(data + 12), eod_now());
}

/* EOD_DRAW_SKIP=HEXRET (testing only): draws made from that return address are skipped entirely (return with the stack cleaned), to find which caller draws the pre-race panel (DESIGN.md, Widescreen). */
static void draw_chain(uint32_t data, uint32_t stride, uint32_t count);
static int draw_skip(void)
{
    static int init;
    static uint32_t want;
    if (!init) {
        const char *e = getenv("EOD_DRAW_SKIP");
        want = e ? (uint32_t)strtoul(e, NULL, 16) : 0;
        init = 1;
    }
    return want && MEM32(g_esp) == want;
}
extern void sub_001CD3E0_gen(void);
void sub_001CD3E0(void) { draw_log("up", MEM32(g_esp + 12), MEM32(g_esp + 16), MEM32(g_esp + 8)); draw_chain(MEM32(g_esp + 12), MEM32(g_esp + 16), MEM32(g_esp + 8)); if (draw_skip()) { g_esp += 20; return; } sub_001CD3E0_gen(); }
extern void sub_001CD590_gen(void);
void sub_001CD590(void) { draw_log("idxup", MEM32(g_esp + 16), MEM32(g_esp + 20), MEM32(g_esp + 8)); draw_chain(MEM32(g_esp + 16), MEM32(g_esp + 20), MEM32(g_esp + 8)); if (draw_skip()) { g_esp += 24; return; } sub_001CD590_gen(); }

/* EOD_DRAW_TRACE=1: the other two draw paths, by caller only (no vertex data
 * reachable here): 0x1CD710 DrawIndexedVertices and 0x1CD9F0 End (immediate mode). */
static void draw_caller_log(const char *fn)
{
    static int on = -1;
    static uint32_t seen[256][2];
    static unsigned n;
    uint32_t ret = MEM32(g_esp), i;
    if (on < 0)
        on = eod_opt("EOD_DRAW_TRACE");
    if (!on || n >= 256)
        return;
    for (i = 0; i < n && !(seen[i][0] == ret && seen[i][1] == (uint32_t)fn[0]); i++)
        ;
    if (i < n)
        return;
    seen[n][0] = ret;
    seen[n++][1] = (uint32_t)fn[0];
    fprintf(stderr, "[EOD] draw %s ret %06X type %u a1 %u a2 %u at t=%.2f\n", fn, ret,
            MEM32(g_esp + 4), MEM32(g_esp + 8), MEM32(g_esp + 12), eod_now());
}
extern void sub_001CD710_gen(void);
void sub_001CD710(void) { draw_caller_log("idx"); if (draw_skip()) { g_esp += 16; return; } sub_001CD710_gen(); }
extern void sub_001CD9F0_gen(void);
void sub_001CD9F0(void) { draw_caller_log("end"); sub_001CD9F0_gen(); }

/* EOD_DRAW_CHAIN=1 (testing only): from 15 s after the first draw, one line per distinct
 * (caller chain, x range) of the user-pointer draws: the three return addresses up the
 * frame chain, vertex count, stride, x range of the first 4 vertices. The pre-race panel
 * is up at about 20 s on the tools/shots.sh route (DESIGN.md, Widescreen). */
static void draw_chain(uint32_t data, uint32_t stride, uint32_t count)
{
    static int on = -1;
    static double t0;
    static uint32_t seen[600][6];
    static unsigned n;
    uint32_t key[6], i, bp = g_ebp;
    float minx = 1e30f, maxx = -1e30f;
    if (on < 0)
        on = eod_opt("EOD_DRAW_CHAIN");
    if (!on || n >= 600 || !data || stride < 8 || stride > 128)
        return;
    if (t0 == 0)
        t0 = eod_now();
    if (eod_now() - t0 < 15.0)
        return;
    key[0] = MEM32(g_esp);
    key[1] = bp ? MEM32(bp + 4) : 0;
    key[2] = (bp && MEM32(bp)) ? MEM32(MEM32(bp) + 4) : 0;
    for (i = 0; i < 4; i++) {
        float x = MEMF(data + i * stride);
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
    }
    key[3] = count;
    key[4] = (uint32_t)(int32_t)(minx);
    key[5] = (uint32_t)(int32_t)(maxx);
    for (i = 0; i < n && memcmp(seen[i], key, sizeof key); i++)
        ;
    if (i < n)
        return;
    memcpy(seen[n++], key, sizeof key);
    fprintf(stderr, "[EOD] chain %06X %06X %06X count %u stride %u x %.1f..%.1f t=%.2f\n",
            key[0], key[1], key[2], count, stride, minx, maxx, eod_now() - t0);
}

/* EOD_QUAD_TRACE=1 (testing only): 0x13CB00 is the game's indexed triangle draw from user
 * memory (indices [esp+4], count [esp+8], vertices in ebx, format flags in eax, stride =
 * eax & 0x3F) [verified: Ghidra decompile of 0x13CB00 and the draw trace, DESIGN.md
 * Widescreen]. From 15 s into the run, one line per distinct (caller, x range, y range)
 * of the first 8 vertices, to find who draws the pre-race panel. */
extern void sub_0013CB00_gen(void);
void sub_0013CB00(void)
{
    static int on = -1;
    static double t0;
    static uint32_t seen[400][5];
    static unsigned n;
    if (on < 0)
        on = eod_opt("EOD_QUAD_TRACE");
    if (on && n < 400) {
        uint32_t stride = g_eax & 0x3F, cnt = MEM32(g_esp + 8), vp = g_ebx, i, key[5];
        float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
        if (t0 == 0)
            t0 = eod_now();
        if (eod_now() - t0 >= 15.0 && stride >= 8 && vp) {
            for (i = 0; i < 8; i++) {
                float x = MEMF(vp + i * stride), y = MEMF(vp + i * stride + 4);
                if (x < minx) minx = x;
                if (x > maxx) maxx = x;
                if (y < miny) miny = y;
                if (y > maxy) maxy = y;
            }
            key[0] = MEM32(g_esp);
            key[1] = (uint32_t)(int32_t)minx;
            key[2] = (uint32_t)(int32_t)maxx;
            key[3] = (uint32_t)(int32_t)miny;
            key[4] = (uint32_t)(int32_t)maxy;
            for (i = 0; i < n && memcmp(seen[i], key, sizeof key); i++)
                ;
            if (i == n) {
                memcpy(seen[n++], key, sizeof key);
                fprintf(stderr, "[EOD] quad ret %06X fmt %08X stride %u count %u x %.1f..%.1f y %.1f..%.1f t=%.2f\n",
                        key[0], g_eax, stride, cnt, minx, maxx, miny, maxy, eod_now() - t0);
            }
        }
    }
    sub_0013CB00_gen();
}

/* The game's menus: this port's rows (pc_menu.c). 0x000D3EE0 runs a menu
 * screen until it closes (esi: { layout name, item table, callback, layout,
 * second layout }; returns the chosen item) and 0x000D3FC0 loads a layout
 * (eax: its name) [verified: disassembly of both]. */
#include "pc_menu.h"
extern void sub_000D3EE0_gen(void);

/* EOD_MENU_LOG=1 (testing): each menu screen as it opens, with its items (name:type:result), and what it closed
 * with. tools/play.py steers by these lines. */
static const char *menu_text(uint32_t va, char *out, size_t size)
{
    size_t i = 0;
    if (va >= 0x10000u && (va < 0x04000000u || (va >= 0x80000000u && va < 0x84000000u)))
        for (; i + 1 < size; i++) {
            uint8_t c = MEM8(va + (uint32_t)i);
            if (c < 0x20 || c > 0x7E) break;
            out[i] = c == ' ' ? '_' : (char)c;
        }
    out[i] = 0;
    return out;
}
static void menu_log(uint32_t dlg, const char *what, int32_t result)
{
    static int on = -1, depth;
    char t[64], line[1024];
    uint32_t it = MEM32(dlg + 4), i;
    size_t n;
    if (on < 0) on = eod_opt("EOD_MENU_LOG");
    if (!on) return;
    {   /* the career: money, reputation, rank (0 is first), last eve [guess from 0x00110590 and 0x00145B30] */
        static uint32_t was[4];
        uint32_t me = MEM32(0x002BF70C), now[4] = { 0 }, eve = MEM32(0x002BF72C);
        if (me >= 0x10000u && eve >= 0x10000u) {
            now[0] = MEM32(me + 4); now[1] = MEM32(me + 8); now[2] = MEM32(eve); now[3] = MEM16(eve + 0x1A);
            if (memcmp(was, now, sizeof now)) {
                memcpy(was, now, sizeof now);
                fprintf(stderr, "[EOD] career money=%d reputation=%d rank=%d eve=%d\n", (int32_t)now[0], (int32_t)now[1], (int32_t)now[2], (int32_t)now[3]);
            }
        }
    }
    if (what[0] == 'c') {
        fprintf(stderr, "[EOD] menu close %s result=%d depth=%d\n", menu_text(MEM32(dlg), t, sizeof t), result, --depth);
        return;
    }
    n = (size_t)snprintf(line, sizeof line, "[EOD] menu open %s depth=%d items", menu_text(MEM32(dlg), t, sizeof t), ++depth);
    for (i = 0; it && i < 40 && MEM32(it + i * 20 + 4) != 0x7B && n < sizeof line - 90; i++)
        n += (size_t)snprintf(line + n, sizeof line - n, " %s:%X:%d", menu_text(MEM32(it + i * 20), t, 48),
                              MEM32(it + i * 20 + 4), (int32_t)MEM32(it + i * 20 + 12));
    fprintf(stderr, "%s\n", line);
}
void sub_000D3EE0(void)
{
    uint32_t dlg = g_esi, result;
    eod_menu_was was;

    eod_menu_open(dlg, &was);
    menu_log(dlg, "open", 0);
    sub_000D3EE0_gen();
    result = g_eax;
    menu_log(dlg, "close", (int32_t)result);
    eod_menu_close(dlg, &was, result);
    g_eax = result;
}

extern void sub_000D3FC0_gen(void);
void sub_000D3FC0(void)
{
    uint32_t name = g_eax;

    sub_000D3FC0_gen();
    eod_menu_layout(name, g_eax);
}

/* A key handler (no arguments, al: 1 ends the dialog) that the game's other
 * main menu (0x000F52B0) uses for B; pc_menu.c's QUIT borrows it. */
extern void sub_000F5290_gen(void);
void sub_000F5290(void)
{
    if (!eod_menu_quit_pressed()) {
        sub_000F5290_gen();
        return;
    }
    g_eax &= ~0xFFu;        /* the menu stays */
    g_esp += 4;
}
