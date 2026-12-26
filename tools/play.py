#!/usr/bin/env python3
"""Plays the game with nobody at it: reads the menu log (EOD_MENU_LOG) and presses buttons by which screen is up, not by the clock.

   tools/play.py BIN OUT SECONDS SAVES [LAYOUT=press,press...]...

LAYOUT is a menu's layout name; its presses are sent in order, one set per visit, then the default (A) every 3 s while the
screen stays; with no menu up and no HUD, A as well. "LAYOUT@2=..." is for the second visit only. "roam=..." is sent while driving round the
town in a career, "roam@2=..." after the second return to it. "-" waits; "quit" ends the run. Pictures s*.bmp and run.log go to OUT."""
import os, re, signal, subprocess, sys, time
B, OUT, SECS, SAVES = sys.argv[1], os.path.abspath(sys.argv[2]), float(sys.argv[3]), os.path.abspath(sys.argv[4])
plan = dict(a.split('=', 1) for a in sys.argv[5:])
os.makedirs(OUT, exist_ok=True); os.makedirs(SAVES, exist_ok=True)
pad = OUT + '/pad'; open(pad, 'w').close(); logp = OUT + '/run.log'
env = dict(os.environ, EOD_SKIP_INTRO='1', EOD_GAME_DRIVER='1', EOD_TELEMETRY='1', EOD_MENU_LOG='1', EOD_FILM_SHOTS=OUT + '/s,' + os.environ.get('SHOT_MS', '1000'), RECOMP_PAD_LIVE=pad, RECOMP_HANG_WATCHDOG='30')
g = subprocess.Popen([B, '--headless', '--game-dir', os.environ.get('EOD_GAME_DIR', os.path.expanduser('~/.local/share/eod-native/game')), '--save-dir', SAVES], stdout=open(logp, 'w'), stderr=subprocess.STDOUT, env=env)
f = open(logp, errors='replace'); t0 = time.time(); stack = []; visits = {}; todo = []; roam = 0; roaming = False; due = t0 + 6; last_hud = 0; n = 0; why = 'time is up'
def note(*a): print('%6.1f' % (time.time() - t0), *a, flush=True)
while time.time() - t0 < SECS:
    if g.poll() is not None: why = 'the game exited with %d' % g.returncode; break
    line = f.readline()
    while line:
        m = re.search(r'\[EOD\] menu (open|close) (\S*)(.*)', line)
        if m and m[1] == 'open':
            v = visits[m[2]] = visits.get(m[2], 0) + 1; stack.append(m[2]); note('open', m[2], '#%d' % v, m[3].strip()[:300])
            p = plan.get('%s@%d' % (m[2], v), plan.get(m[2], '')); todo = [x for x in p.split(',') if x]; due = time.time() + 2.0; n = 0
        elif m:
            note('close', m[2], m[3].strip()); stack = stack[:-1]; todo = []; due = time.time() + 3
        elif '[EOD] race ' in line:
            now = time.time(); r = 'kind=0x8000226' in line
            if r and (not roaming or now - last_hud > 8):
                roam += 1; note('driving round the town, visit', roam)
                todo = [x for x in plan.get('roam@%d' % roam, plan.get('roam', '')).split(',') if x]; due = now + 4; stack = []
            roaming = r; last_hud = now
        elif '[EOD] career ' in line: note(line.strip())
        elif '[CRASH]' in line or 'Panic' in line: note(line.strip()[:200])
        line = f.readline()
    now = time.time()
    if now >= due and (now - last_hud > 3 or (roaming and todo)):
        k = todo.pop(0) if todo else 'a'
        n += 1; due = now + (0.8 if todo else 3.0)
        if k == 'quit': why = 'the plan ended'; break
        if k != '-':
            open(pad, 'a').write(k + ('' if ':' in k else ':150') + '\n'); note('press', k, 'in', stack[-1] if stack else 'the town' if roaming and now - last_hud < 3 else 'no menu')
    time.sleep(0.05)
note(why)
if g.poll() is None:
    g.send_signal(signal.SIGINT)
    try: g.wait(20)
    except subprocess.TimeoutExpired: g.kill(); note('had to kill it')
