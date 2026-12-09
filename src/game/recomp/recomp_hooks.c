/**
 * Hooks on the title's own functions: the generated body runs as sub_X_gen,
 * and calls, tail jumps and the dispatch entry reach the sub_X defined here
 * first. Found by the lifter's --exclude-manual scan of this file (regen.sh),
 * so a change to the set of wrapped functions needs a regeneration.
 *
 * Both hooks here are for testing: race telemetry and a test driver
 * (EOD_TELEMETRY, EOD_AUTOPILOT). Without those variables they only call
 * the game's own code.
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

void sub_00025930(void)
{
    static int level = -1;
    static double t0, next, next_dump;

    if (level < 0) {
        const char *e = getenv("EOD_TELEMETRY"), *a = getenv("EOD_AUTOPILOT");
        const char *sg = getenv("EOD_AP_SIGN");
        level = e ? atoi(e) : 0;
        ap.on = a && *a && *a != '0';
        ap.sign = sg && atoi(sg) < 0 ? -1 : 1;
    }
    if (level > 0 || ap.on) {
        uint32_t ctx = MEM32(EOD_RACE_CTX);
        uint32_t car = ctx ? MEM32(ctx + EOD_CTX_PLAYERCAR) : 0;
        double now = eod_now();

        if (!t0)
            t0 = now;
        if (car && eod_carlike(car)) {
            ap.last_hud = now;
            if (ap.on)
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
extern void sub_001DCC92_gen(void);

void sub_001DCC92(void)
{
    uint32_t state = MEM32(g_esp + 8);  /* [esp] is the return address */

    static unsigned calls;
    static double next_log;
    uint32_t handle = MEM32(g_esp + 4);
    int wrote = 0;

    sub_001DCC92_gen();
    if (ap.on && g_eax == 0 && state && eod_now() - ap.last_hud < 0.5) {
        MEM8(state + 4 + 2 + 6) = ap.brake;     /* LT */
        MEM8(state + 4 + 2 + 7) = ap.throttle;  /* RT */
        MEM16(state + 4 + 0xA) = (uint16_t)ap.steer;
        MEM8(state + 4 + 2 + 1) = ap.reversing ? 255 : 0;   /* B */
        MEM16(state + 4) = (uint16_t)(MEM16(state + 4) | ap.buttons);
        wrote = 1;
    }
    calls++;
    if (ap.on && getenv("EOD_AP_DEBUG") && eod_now() >= next_log) {
        fprintf(stderr, "[EOD] XInputGetState #%u handle=0x%08X rc=0x%X wrote=%d"
                " btn=%04X lt=%u rt=%u lx=%d\n", calls, handle, g_eax, wrote,
                MEM16(state + 4), MEM8(state + 0xC), MEM8(state + 0xD),
                (int16_t)MEM16(state + 0xE));
        next_log = eod_now() + 2.0;
    }
}
