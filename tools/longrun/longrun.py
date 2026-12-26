#!/usr/bin/env python3
"""Driver for the long reconnect run (env:ledger_long).

The panel runs 15-minute cycles (lib/hacore/src/longrun_plan.h) and prints a marker line when it wants an outage:

    LONGRUN cycle=3 kind=stop180 stop_s=180 action=RESTART

This script reads the panel's serial output, logs every line with a time stamp, and on that marker acts on the Home Assistant
container over SSH: a restart (stop_s=0), or a stop for stop_s seconds and then a start. For a stop, the start is scheduled on the NAS in
the same SSH command, so the container comes back even if this script or the PC dies. When the script ends, for any reason it can catch,
it starts the container if it is not running.

    python3 longrun.py [-c longrun.json]           run (opening the serial port resets the panel, which starts the run)
    python3 longrun.py --summary LOGFILE           print the heap numbers of each cycle from a log
    python3 -m unittest test_longrun               tests (no hardware, no network)

Config: see longrun.example.json. Needs pyserial (the PlatformIO python has it). Nothing here prints or stores a token, an address or a name.
"""
import argparse
import json
import os
import re
import shlex
import signal
import subprocess
import sys
import time

MARKER = re.compile(r"LONGRUN cycle=(\d+) kind=(\w+) stop_s=(\d+) action=RESTART")
DONE = re.compile(r"LONGRUN complete cycles=(\d+)")
HEAP = re.compile(r"heap (long \w+|soak) +internal +(\d+) KB \(min (\d+), largest block (\d+)\)")
NAME_OK = re.compile(r"^[A-Za-z0-9_.-]+$")
KEYS = ("serial_port", "baud", "ssh_host", "docker_bin", "container", "log_dir", "max_stop_s", "max_hours")


def load_config(path):
    with open(path) as f:
        cfg = json.load(f)
    missing = [k for k in KEYS if k not in cfg]
    if missing:
        raise SystemExit("config %s lacks: %s" % (path, ", ".join(missing)))
    if not NAME_OK.match(str(cfg["container"])) or not NAME_OK.match(str(cfg["ssh_host"])):
        raise SystemExit("container and ssh_host may hold letters, digits, . _ - only")
    cfg["log_dir"] = os.path.expanduser(cfg["log_dir"])
    return cfg


def parse_marker(line):
    """(cycle, kind, stop_s) for a RESTART marker line, else None."""
    m = MARKER.search(line)
    return (int(m.group(1)), m.group(2), int(m.group(3))) if m else None


def remote_command(cfg, stop_s):
    """The shell command run on the NAS. A restart is one docker call. A stop is stop, wait, start, all detached on the NAS."""
    d = shlex.quote(cfg["docker_bin"])
    c = shlex.quote(cfg["container"])
    if stop_s <= 0:
        return "%s restart %s" % (d, c)
    if stop_s > int(cfg["max_stop_s"]):
        raise ValueError("stop_s %d is over max_stop_s %d" % (stop_s, cfg["max_stop_s"]))
    inner = "%s stop %s; sleep %d; %s start %s" % (d, c, stop_s, d, c)
    return "nohup sh -c %s >/dev/null 2>&1 &" % shlex.quote(inner)


def ssh(cfg, command, timeout=90):
    argv = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=10", cfg["ssh_host"], command]
    r = subprocess.run(argv, capture_output=True, text=True, timeout=timeout)
    return r.returncode, (r.stdout + r.stderr)


def running(cfg):
    code, out = ssh(cfg, "%s ps --filter name=^%s$ --format '{{.Status}}'" % (shlex.quote(cfg["docker_bin"]), shlex.quote(cfg["container"])), 30)
    return code == 0 and out.strip().startswith("Up")


def ensure_started(cfg, log):
    try:
        if not running(cfg):
            code, _ = ssh(cfg, "%s start %s" % (shlex.quote(cfg["docker_bin"]), shlex.quote(cfg["container"])), 60)
            log("DRIVER container was not running; start exit %d" % code)
        else:
            log("DRIVER container is running")
    except Exception as e:  # the log line is the report; there is nothing more to do from here
        log("DRIVER could not check the container: %s" % type(e).__name__)


def summary(path):
    """One line per heartbeat-or-marker heap reading, then the lowest/highest of each number."""
    rows = []
    with open(path, errors="replace") as f:
        for line in f:
            m = HEAP.search(line)
            if m:
                rows.append((m.group(1), int(m.group(2)), int(m.group(3)), int(m.group(4))))
    if not rows:
        print("no heap lines")
        return
    for tag in ("long start", "long pre", "long after"):
        sel = [r for r in rows if r[0] == tag]
        if sel:
            print("%-11s n=%-3d internal free %s KB   largest block %s KB" % (tag, len(sel), ",".join(str(r[1]) for r in sel), ",".join(str(r[3]) for r in sel)))
    soak = [r for r in rows if r[0] == "soak"]
    if soak:
        print("heartbeats  n=%d  internal free %d..%d KB, lowest ever %d KB, largest block %d..%d KB" % (
            len(soak), min(r[1] for r in soak), max(r[1] for r in soak), min(r[2] for r in soak), min(r[3] for r in soak), max(r[3] for r in soak)))


def run(cfg):
    import serial  # pyserial; imported here so the tests need nothing installed
    os.makedirs(cfg["log_dir"], mode=0o700, exist_ok=True)
    path = os.path.join(cfg["log_dir"], "longrun-%s.log" % time.strftime("%Y%m%d-%H%M%S"))
    out = os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT, 0o600), "w")

    def log(msg):
        out.write("%s %s\n" % (time.strftime("%H:%M:%S"), msg))
        out.flush()

    stop = {"now": False}

    def on_signal(signum, _frame):
        stop["now"] = True

    signal.signal(signal.SIGINT, on_signal)
    signal.signal(signal.SIGTERM, on_signal)
    log("DRIVER start, log %s" % os.path.basename(path))
    print("log:", path)
    ensure_started(cfg, log)
    deadline = time.time() + float(cfg["max_hours"]) * 3600
    seen = set()
    port = None
    buf = b""
    complete = False
    while not stop["now"] and time.time() < deadline and not complete:
        try:
            if port is None:
                if not os.path.exists(cfg["serial_port"]):
                    time.sleep(0.5)
                    continue
                port = serial.Serial(cfg["serial_port"], int(cfg["baud"]), timeout=0.5)
                log("DRIVER serial open")
            buf += port.read(4096)
        except (serial.SerialException, OSError):
            port = None
            log("DRIVER serial lost")
            time.sleep(0.5)
            continue
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            line = raw.decode("utf-8", "replace").rstrip("\r")
            log(line)
            mk = parse_marker(line)
            if mk and mk[0] not in seen:
                seen.add(mk[0])
                cycle, kind, stop_s = mk
                try:
                    cmd = remote_command(cfg, stop_s)
                    code, text = ssh(cfg, cmd)
                    log("DRIVER cycle %d %s: ssh exit %d %s" % (cycle, kind, code, text.strip().replace("\n", " ")[:120]))
                except Exception as e:
                    log("DRIVER cycle %d %s failed: %s" % (cycle, kind, type(e).__name__))
            if DONE.search(line):
                complete = True
    log("DRIVER ending (%s)" % ("complete" if complete else "signal or time limit"))
    if port:
        port.close()
    ensure_started(cfg, log)
    summary(path)
    out.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("-c", "--config", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "longrun.json"))
    ap.add_argument("--summary", metavar="LOGFILE")
    a = ap.parse_args()
    if a.summary:
        summary(a.summary)
        return
    run(load_config(a.config))


if __name__ == "__main__":
    main()
