#!/usr/bin/env python3
"""Drive the real Dead Perimeter game (Godot 4.8) headlessly-with-pixels under Xvfb.

  drive.py start [--seed N] [--locale en|nl] [--scene res://scenes/game.tscn]
  drive.py send "cmd" ["cmd" ...]     # each waits for its JSON reply, prints it
  drive.py run FILE                   # send every non-empty, non-# line of FILE
  drive.py log                        # tail of Godot's stdout/stderr
  drive.py stop

Commands are those listed at the top of driver.gd (wait, key, hold, move, click,
drag, wheel, press, buttons, eval, scene, ss, quit). Run from the repo root.
"""
import json, os, pathlib, shutil, signal, subprocess, sys, time

ROOT = pathlib.Path(__file__).resolve().parents[3]          # repo root
SKILL = pathlib.Path(__file__).resolve().parent
STATE = pathlib.Path(os.environ.get("DP_DRIVER_DIR", "/tmp/dp-driver"))
GODOT = os.environ.get("GODOT", "/tmp/godot/Godot_v4.8-stable_linux.x86_64")
INBOX, OUTBOX, PID, LOG = STATE / "inbox", STATE / "outbox", STATE / "pid", STATE / "godot.log"


def _lines():
    return OUTBOX.read_text().splitlines() if OUTBOX.exists() else []


def _wait_lines(n, timeout):
    end = time.time() + timeout
    while time.time() < end:
        ls = _lines()
        if len(ls) >= n:
            return ls
        if PID.exists() and not _alive(int(PID.read_text())):
            sys.exit("godot exited; see: drive.py log")
        time.sleep(0.05)
    sys.exit(f"timeout waiting for reply ({timeout}s); see: drive.py log")


def _alive(pid):
    try:
        os.kill(pid, 0)
        return True
    except OSError:
        return False


def start(argv):
    if PID.exists() and _alive(int(PID.read_text())):
        sys.exit("already running; drive.py stop first")
    shutil.rmtree(STATE, ignore_errors=True)
    STATE.mkdir(parents=True)
    INBOX.write_text("")
    user = [f"--inbox={INBOX}", f"--outbox={OUTBOX}"]
    it = iter(argv)
    for a in it:
        user.append(f"--{a.lstrip('-')}={next(it)}")
    cmd = ["xvfb-run", "-a", "-s", "-screen 0 1920x1080x24", GODOT, "--path", str(ROOT / "game"),
           "--audio-driver", "Dummy", "--rendering-driver", "opengl3", "--rendering-method", "gl_compatibility",
           "--resolution", "1920x1080", "--script", str(SKILL / "driver.gd"), "--"] + user
    log = open(LOG, "w")
    p = subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
    PID.write_text(str(p.pid))
    _wait_lines(1, 60)
    print(_lines()[0])


def send(cmds):
    for c in cmds:
        n = len(_lines()) + 1
        with open(INBOX, "a") as f:
            f.write(c.strip() + "\n")
        frames = int(c.split()[1]) if c.startswith("wait") else 0
        print(_wait_lines(n, 60 + frames)[n - 1], flush=True)  # llvmpipe: ~1-5 fps in-game


def stop():
    if PID.exists():
        try:
            os.killpg(int(PID.read_text()), signal.SIGTERM)
        except OSError:
            pass
        PID.unlink()
    print("stopped")


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    op, rest = sys.argv[1], sys.argv[2:]
    if op == "start":
        start(rest)
    elif op == "send":
        send(rest)
    elif op == "run":
        send([l for l in pathlib.Path(rest[0]).read_text().splitlines() if l.strip() and not l.lstrip().startswith("#")])
    elif op == "log":
        print("".join(LOG.read_text().splitlines(True)[-40:]))
    elif op == "stop":
        stop()
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
