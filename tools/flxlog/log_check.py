#!/usr/bin/env python3
# AI disclaimer: this file was written autonomously by an AI agent (Claude).
"""Reads the FLXXX3 logs of the PC and the phone and lists what went wrong.

    python3 -I log_check.py [--days N] [--phone IP:PORT] [--pc-only] [--all]
    python3 -I log_check.py --file FLXXX3-log-....txt     a log sent with UTILITY > SEND LOG

Only reads: PC logs from the settings folder, crashes from the Windows event log, phone logs
through adb (copied to ~/flxxx3-logs/phone, which also keeps logs the phone has rotated away).
"""
import argparse
import collections
import datetime as dt
import hashlib
import os
import pathlib
import re
import subprocess

PC_LOGS = pathlib.Path("/mnt/c/Dev/FLXXX3-win/settings")
STORE = pathlib.Path.home() / "flxxx3-logs"
PHONE_DIR = "/sdcard/Android/data/de.biggo.flxxx3/files/Documents"
ADB = "/usr/lib/android-sdk/platform-tools/adb"

LINE = re.compile(r"^(\d\d:\d\d:\d\d)\.\d+ (Debug|Info|Warning|Critical|Fatal) \[([^\]]*)\] (.*)")
# Known and harmless; --all shows them too.
HARMLESS = re.compile(
    r"vinylcontrol_|show_intro_outro_cues|\"\[Main\]\" , (\"\"|\"limiter\"|\"gain\")"
    r"|Tried to initialize CO|VisualPlayPosition|QmlWaveformRendererStem"
    r"|SoundManager::(un)?configureOutput|Timers cannot be stopped from another"
    r"|removeDatabase: connection|makeCurrent\(\)|Failed to make context current"
    r"|Failed to start frame|eglSwapBuffers|Skipping access check|Example of a"
    r"|Matched \d+ ambiguous|Local files for matching|saved sound devices not found"
    r"|flxxx3\.db ready|rekordbox library \(|library read|window blur|graphics:"
)
# Normal events of the app, not faults.
EVENT = re.compile(
    r"^FLXXX3 (start|end|loaded|level|mode|status|system command|sound opened|controller"
    r"|player without mixer|output changed|sound asleep|sound awake|last exit|window|settings|player: track came|send log)"
)
BAD_EXIT = re.compile(r"CRASH|NOT RESPONDING|LOW MEMORY|TOO MUCH|start failed|killed by a signal")
FAULT = re.compile(r"^FLXXX3 (blocked|dropouts|load failed|deck key empty)")


def run(cmd, timeout):
    try:
        done = subprocess.run(cmd, capture_output=True, timeout=timeout, stdin=subprocess.DEVNULL)
        return done.stdout.decode("utf-8", "replace") if done.returncode == 0 else None
    except (OSError, subprocess.TimeoutExpired):
        return None


def fetch_phone(serial):
    """Copies the phone logs; the name is the start time, so nothing is overwritten."""
    if not serial:
        rows = (run([ADB, "devices"], 10) or "").splitlines()
        serials = [r.split()[0] for r in rows if r.endswith("\tdevice")]
        if not serials:
            return "phone not connected (adb): only logs copied earlier"
        serial = serials[0]
    listing = run([ADB, "-s", serial, "shell", "ls", PHONE_DIR], 15)
    if listing is None:
        return f"phone {serial} not reachable: only logs copied earlier"
    folder = STORE / "phone"
    folder.mkdir(parents=True, exist_ok=True)
    count = 0
    for name in listing.split():
        if not re.fullmatch(r"mixxx\.log(\.\d+)?|crash\.txt", name):
            continue
        data = run([ADB, "-s", serial, "exec-out", "cat", f"{PHONE_DIR}/{name}"], 60)
        if not data:
            continue
        if name == "crash.txt":
            target = "crash.txt"
        else:
            found = re.search(r"FLXXX3 start (\S+)", data)
            key = found.group(1).replace(":", "-") if found else hashlib.sha1(
                data[:2000].encode()).hexdigest()[:12]
            target = f"{key}.log"
        (folder / target).write_text(data, encoding="utf-8")
        count += 1
    return f"phone {serial}: {count} files read"


def normalized(text):
    text = re.sub(r"0x[0-9a-f]+", "0x..", text)
    if "without key" in text:  # one kind, not one for every track
        text = re.sub(r'"[^"]*"', '""', text)
    return re.sub(r"\d+(\.\d+)?", "N", text)


def parse(path):
    """One log file = one start of the app."""
    entries = []
    for raw in path.read_text(encoding="utf-8", errors="replace").splitlines():
        m = LINE.match(raw)
        if m:
            entries.append([m[1], m[2], m[4]])
        elif entries and raw.strip():
            entries[-1][2] += " / " + raw.strip()
            if raw.startswith("Maximum log file size"):
                entries.append(["", "Critical", "log file full, the rest is missing"])
    start = None
    for _, _, text in entries:
        m = re.match(r"FLXXX3 start (\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d)", text)
        if m:
            start = dt.datetime.fromisoformat(m[1])
            break
    if start is None:  # logs from before 2026-12-23 on the PC have no date inside
        start = dt.datetime.fromtimestamp(path.stat().st_mtime)
    return start, entries


def report(title, files, since, show_all, ends_normally=False):
    print(f"\n===== {title} =====")
    runs = sorted((parse(p) + (p,) for p in files), key=lambda r: r[0])
    runs = [r for r in runs if r[0] >= since and r[1]]
    if not runs:
        print("no logs in this time")
        return
    print(f"{len(runs)} starts, {runs[0][0]:%d.%m. %H:%M} to {runs[-1][0]:%d.%m. %H:%M}")
    faults, other = [], collections.OrderedDict()
    no_end = 0
    for start, entries, path in runs:
        if not any(t.startswith("FLXXX3 end") for _, _, t in entries):
            no_end += 1
            # The PC always writes the end; without it (and not the newest log): a crash.
            dated = any(t.startswith("FLXXX3 start 2") for _, _, t in entries)
            if ends_normally and dated and path != runs[-1][2]:
                faults.append((f"{start:%d.%m.} {entries[-1][0]}",
                               "ended without the closing line (crash or killed), last: "
                               + entries[-1][2], path.name))
        for clock, level, text in entries:
            stamp = f"{start:%d.%m.} {clock}"
            if text.startswith("FLXXX3 last exit"):
                if BAD_EXIT.search(text):
                    # (Named again by the next starts until there is a newer one.)
                    if all(known != text for _, known, _ in faults):
                        faults.append((stamp, text, path.name))
                continue
            if FAULT.search(text) or level in ("Critical", "Fatal"):
                faults.append((stamp, text, path.name))
                continue
            if level != "Warning" or EVENT.match(text):
                continue
            if not show_all and HARMLESS.search(text):
                continue
            item = other.setdefault(normalized(text), [0, stamp, stamp, text, path.name])
            item[0] += 1
            item[2] = stamp
    if not ends_normally:
        print(f"{no_end} ended by Android without a closing line (normal; see last exit)")
    print(f"\n-- faults: {len(faults)}")
    for stamp, text, name in faults[-60:]:
        print(f"{stamp}  {text[:260]}  [{name}]")
    print(f"\n-- other warnings: {len(other)} kinds")
    for count, first, last, text, name in sorted(other.values(), key=lambda i: -i[0])[:40]:
        print(f"{count:5}x  {first} .. {last}  {text[:220]}  [{name}]")
    levels = [(f"{s:%d.%m.} {c}", t) for s, e, _ in runs for c, _, t in e
              if t.startswith("FLXXX3 level:")]
    if levels:
        print(f"\n-- player levels, last {min(15, len(levels))} of {len(levels)}")
        for stamp, text in levels[-15:]:
            print(f"{stamp}  {text[:220]}")


def check_bundle(path, show_all):
    text = path.read_text(encoding="utf-8", errors="replace")
    head, *parts = re.split(r"^===== (.+?) =====$", text, flags=re.M)
    print(head.strip())
    folder = STORE / "received" / path.stem
    folder.mkdir(parents=True, exist_ok=True)
    files = []
    for name, body in zip(parts[::2], parts[1::2]):
        if name == "CRASHES":
            print("\n-- crashes\n" + body.strip()[-6000:])
            continue
        found = re.fullmatch(r"LOG (mixxx\.log(?:\.\d+)?) \| (\S+)", name)
        if found:
            target = folder / found[1]
            target.write_text(body.lstrip("\n"), encoding="utf-8")
            stamp = dt.datetime.fromisoformat(found[2]).timestamp()
            os.utime(target, (stamp, stamp))  # logs without a date inside use the file time
            files.append(target)
    report("SENT LOG", files, dt.datetime.min, show_all, "Windows" in head)


def windows_crashes(days):
    script = (
        "Get-WinEvent -FilterHashtable @{LogName='Application';Id=1000,1002;"
        f"StartTime=(Get-Date).AddDays(-{days})}} -ErrorAction SilentlyContinue | "
        "Where-Object { $_.Message -match 'mixxx|FLXXX3' } | ForEach-Object { "
        "$_.TimeCreated.ToString('s') + ' ' + $(if ($_.Id -eq 1002) {'HANG '} else {'CRASH '}) + "
        "(($_.Properties | Select-Object -First 8 | ForEach-Object { $_.Value }) -join ' | ') }; exit 0"
    )
    out = run(["/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe",
               "-NoProfile", "-Command", script], 60)
    print("\n-- Windows event log (crashes, hangs)")
    if out is None:
        print("could not be read")
    else:
        print(out.replace("\r", "").strip() or "none")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--days", type=int, default=4)
    parser.add_argument("--phone", default="")
    parser.add_argument("--pc-only", action="store_true")
    parser.add_argument("--all", action="store_true", help="also known harmless warnings")
    parser.add_argument("--file", type=pathlib.Path, help="a log sent with SEND LOG")
    args = parser.parse_args()
    if args.file:
        check_bundle(args.file, args.all)
        return
    since = dt.datetime.now() - dt.timedelta(days=args.days)

    report("PC", [p for p in PC_LOGS.glob("mixxx.log*")], since, args.all, True)
    windows_crashes(args.days)
    if args.pc_only:
        return
    print("\n" + fetch_phone(args.phone))
    folder = STORE / "phone"
    report("PHONE", list(folder.glob("*.log")), since, args.all)
    crash = folder / "crash.txt"
    if crash.exists() and crash.stat().st_size:
        print("\n-- crash.txt (all crashes since the installation)")
        print(crash.read_text(encoding="utf-8", errors="replace")[-6000:])


main()
