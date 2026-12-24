"""The late camera of the Identity V renderer, tried through Wine with a benchmark whose true picture and whose hand are known.

late.py RUNTIME off REFERENCE [N...]  the switch off, and on before the alpha of the back buffer may be used: captures 240, 420, 540 are the bytes of another runtime, all four channels
late.py RUNTIME interface REFERENCE [KIND...]  what a program may do with its back buffer (hud_extra.cpp): the colors stay those of another runtime
late.py RUNTIME picture [N...]    half a frame after frame N against the true picture: background, characters, interface, sharpness
late.py RUNTIME pace              refreshes that got a picture, delay and GPU time over the whole timeline
late.py RUNTIME mouse raw|poll|other|off  the camera on the display against the scripted hand. That of another program is not known early, and with the switch off nobody looks
late.py RUNTIME stops             the program rests on a frame in the middle of a turn: back to it within a few refreshes, then nothing is drawn
late.py RUNTIME switch            on and off every 2.6 seconds, also with a thread that is slow to hand over; at the end no more references to the device than without
late.py RUNTIME whole             the same and the pace in a window over the whole display, where pictures are handed over another way
late.py RUNTIME trouble           resize, minimise, hide and cover the window, paced by a timer and by the display

The effects are locked, because they have frozen a whole Mac (scripts/identityv/README.md, "Locked"). So this does nothing unless
the caller has set DXMT_IDV_SCENE_UNSAFE as SceneSwitch.hpp says, and then it CAN FREEZE THE MAC.

It needs a runtime from scripts/identityv/render/build.sh BASE --scene. Every run opens a window for some seconds and takes no focus. --lock COMMAND goes in front of each run. Results stay in build/idvbench/late."""
import csv
import math
import os
import re
from pathlib import Path
import shlex
import shutil
import struct
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
OUT = ROOT / "build/idvbench/late"
problems = []


def check(good, text):
    print(("ok    " if good else "WRONG ") + text)
    if not good:
        problems.append(text)


def at(values, share):
    values = sorted(values)
    return values[min(len(values)-1, int(len(values)*share))] if values else math.nan


def unlocked():
    """Only the caller may open the lock."""
    if os.environ.get("DXMT_IDV_SCENE_UNSAFE") != "freezes-the-mac":
        sys.exit("Locked: these tests can freeze the whole Mac. See scripts/identityv/README.md, \"Locked\".")


def run(runtime, name, control, *options, meanwhile=None, **more):
    """One run of the benchmark. Returns the folder with what it left."""
    out = OUT / name
    shutil.rmtree(out, ignore_errors=True)
    (out / "dump").mkdir(parents=True)
    settings = out / "control.txt"
    settings.write_text(control)
    env = dict(os.environ, DXMT_IDV_CONTROL=str(settings), DXMT_IDV_METRE="1", DXMT_IDV_LATE_LOG=str(out / "pictures.csv"), DXMT_IDV_LATE_DUMP=str(out / "dump"))
    for name, value in more.items():
        env.pop(name) if value is None else env.update({name: str(value)})
    command = [*LOCK, str(HERE.parent / "run.sh"), runtime, "--effects", "off", "--", *map(str, options)]
    with (out / "out.txt").open("w") as log:
        job = subprocess.Popen(command, cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT)
        begun = None  # The lock may take its time, the run itself may not.
        while job.poll() is None:
            if meanwhile:
                meanwhile(settings)
            else:
                time.sleep(.5)
            if not begun and "Work directory: " in (out / "out.txt").read_text():
                begun = time.time()
            if begun and time.time()-begun > 150:
                job.terminate()
                check(False, f"{name} hangs")
                sys.exit(1)
        code = job.returncode
    text = (out / "out.txt").read_text()
    work = ROOT / text.split("Work directory: ", 1)[1].splitlines()[0]
    for file in [*work.glob("*.csv"), *work.glob("*.bmp"), *work.glob("*.f32"), *work.glob("*.rgba"), *work.glob("logs/*.log"), work / "results.log"]:
        shutil.copy(file, out)
    shutil.rmtree(work)
    if code:
        sys.exit(f"{name} failed:\n{text[-1500:]}")
    return out


def table(out):
    return [{k: float(v) for k, v in r.items()} for r in csv.DictReader((out / "pictures.csv").open()) if r["frame"] != "frame"]


def pictures(out):
    return sorted((r for r in table(out) if r["frame"] > 0), key=lambda r: r["show"])


def longest(out):
    return max(float(r["interval_ms"]) for r in csv.DictReader((out / "frames.csv").open()))


def off(runtime, reference, *frames):
    for frame in frames or (240, 420, 540):
        want = run(reference, f"reference-{frame}", "", "capture", frame)
        for how in ("off", "on"):
            got = run(runtime, f"{how}-{frame}", f"late = {how}\nlate_mouse = {how}\n", "capture", frame)
            check(all((want / f).read_bytes() == (got / f).read_bytes() for f in ("frame.bmp", "frame.rgba", "depth.f32")), f"frame {frame}, late camera {how}: color, alpha and depth are those of the reference")


def said(out):
    lines = [line for f in sorted(out.glob("*.log")) for line in f.read_text(errors="replace").splitlines() if "IDV Late: " in line]
    return [line.split("IDV Late: ", 1)[1].split(", frames with")[0] for line in lines]


def colors(out):
    data = bytearray((out / "frame.rgba").read_bytes())
    data[3::4] = bytes(len(data)//4)
    return data


def interface(runtime, reference, *kinds):
    """Frame 300 after 180 others, so the interface's draws have long been exchanged where that is allowed."""
    words = {"none": "on", "light": "on", "alpha": "refused: blends with the back buffer's alpha", "read": "refused: copied out of the back buffer", "part": "refused: a part is cleared", "depth": "still: a second scene", "view": "refused for good: a shader may read the back buffer", "window": "refused: another window"}
    for kind in kinds or [*words, "later"]:
        how = [] if kind == "none" else ["--interface", "alpha", "--interface-from", 295] if kind == "later" else ["--interface", kind]
        want = run(reference, f"plain-{kind}", "", "hold", 300, *how)
        got = run(runtime, f"with-{kind}", "late = on\n", "hold", 300, *how)
        log = said(got)
        good = (log[-1:] == [words["alpha"]] and "on" in log) if kind == "later" else words[kind] in log and ("on" in log) == (words[kind] == "on")
        check(colors(want) == colors(got), f"interface '{kind}': the back buffer has the colors of the reference")
        check(good, f"interface '{kind}': the log says {' | '.join(log)}")


def light(runtime):
    """A cross that adds light stands still while the scene turns behind it."""
    true, late = [run(runtime, name, "late = on\n", "hold", 520, "--from", 360, "--hud-at", 520, "--interface", "light", *more) for name, more in (("light-true", ["--last", 520.5]), ("light-late", []))]
    pick = lambda out, part: next((out / "dump").glob("*-" + part))
    piece = lambda a, b: error(a, b, (.44, .34, .12, .12))
    plain, moved, whole = piece(pick(true, "shown"), pick(late, "shown")), piece(pick(true, "shown"), pick(late, "half")), error(pick(true, "shown"), pick(late, "half"), (.2, .3, .2, .3))
    check(moved < .6*plain, f"a cross of light: error {plain:.2f} repeated, {moved:.2f} late, {whole:.2f} beside it")


def error(a, b, part):
    """Root of the mean square over a part of two dumped pictures, as shares of the width and the height."""
    total = count = 0
    with a.open("rb") as f, b.open("rb") as g:
        w, h, *_ = struct.unpack("4I", f.read(16))
        g.read(16)
        x, y, wide, high = int(part[0]*w), int(part[1]*h), int(part[2]*w), int(part[3]*h)
        for row in range(y, y+high):
            f.seek(16+(row*w+x)*4), g.seek(16+(row*w+x)*4)
            for i, (p, q) in enumerate(zip(f.read(wide*4), g.read(wide*4))):
                if i % 4 < 3:
                    total += (p-q)**2
                    count += 1
    return math.sqrt(total/count)


def picture(runtime, frames):
    tool = OUT / "compare"
    OUT.mkdir(parents=True, exist_ok=True)
    subprocess.run(["xcrun", "clang++", "-std=c++20", "-O2", "-fobjc-arc", HERE / "compare.mm", "-framework", "Foundation", "-framework", "CoreGraphics", "-framework", "ImageIO", "-o", tool], check=True)

    def ask(*arguments):
        return subprocess.run([tool, *map(str, arguments)], check=True, capture_output=True, text=True).stdout

    for n in frames:
        start = 0 if n < 180 else 120 if n < 360 else 360 if n < 540 else 480
        on = "late = on\n"
        truth = run(runtime, f"true-{n}", on, "hold", n, "--from", start, "--last", n+.5, "--hud-at", n)
        bare = run(runtime, f"bare-{n}", on, "hold", n, "--from", start, "--last", n+.5, "--hud-at", n, "--no-figures")
        late = run(runtime, f"late-{n}", on, "hold", n, "--from", start)
        true, shown, half, share = next((truth / "dump").glob("*-shown")), next((late / "dump").glob("*-shown")), next((late / "dump").glob("*-half")), next((late / "dump").glob("*-share"))
        words = [ask("rms", true, x, truth / "depth.f32", bare / "depth.f32").split() for x in (shown, half)]
        plain, moved = [(float(w[w.index("background")+1]), float(w[w.index("character")+1])) for w in words]
        cost = max(float(line.split()[2]) for line in (late / "dump/times.txt").read_text().splitlines())
        print(f"frame {n}+0.5: error repeated / late: background {plain[0]:.2f} / {moved[0]:.2f}, characters {plain[1]:.2f} / {moved[1]:.2f}")
        check(moved[0] <= .5*plain[0], f"background error at most half of the repeated picture's ({moved[0]/plain[0]:.2f})")
        check(moved[1] <= plain[1], f"characters no worse ({moved[1]/plain[1]:.2f})")
        hidden = ask("fixed", shown, half, share).split()
        check(int(hidden[1]) > 0 and hidden[3] == "0", f"interface: {hidden[1]} pixels hide the scene, {hidden[3]} of them changed")
        check(cost <= 1.7, f"GPU {cost:.2f} ms for a moved picture, alone")
        print("      " + ask("sharp", true, shown, half).replace(str(late / "dump") + "/", "").replace("\n", "\n      ").rstrip())


def pace(runtime, *how):
    out = run(runtime, "pace" + "".join(how), "late = on\n", "bench", "--runs", 1, *how)
    rows = pictures(out)
    tick = at([b["show"]-a["show"] for a, b in zip(rows, rows[1:]) if b["show"]-a["show"] > .004], .5)
    seen = [r for r in rows if r["presented"] > 0]
    due, lost, steps, dropped = 0, 0, [], sum(seen[0]["show"] < r["show"] < seen[-1]["show"] for r in rows if r["presented"] == 0)
    for a, b in zip(seen, seen[1:]):  # Two pictures of a frame are due where one of them was moved. What counts is when they were seen.
        gap = round((b["show"]-a["show"])/tick)
        if (a["turned"] > 0 or b["turned"] > 0) and gap < 20:
            due += gap
            lost += max(0, round((b["presented"]-a["presented"])/tick)-1)
            steps.append((b["presented"]-a["presented"])*1000)
    print(f"{len(rows)} pictures, refresh {tick*1000:.2f} ms, on the display every {at(steps, .05):.2f} / {at(steps, .5):.2f} / {at(steps, .95):.2f} ms (5, 50, 95%)")
    check(lost <= .01*due, f"{due} refreshes due, {lost} without a new picture ({dropped} pictures dropped by the display on the way, {len(rows)-len(seen)-dropped} at the ends)")
    check(at(steps, .95)-at(steps, .05) < 2, f"even: 9 of 10 steps lie within {at(steps, .95)-at(steps, .05):.1f} ms")
    delay = [1000*(r["presented"]-r["encoded"]) for r in seen]
    print(f"camera read to seen {at(delay, .5):.1f} / {at(delay, .99):.1f} ms (50, 99%), GPU beside the game {at([r['gpu_ms'] for r in rows if r['turned'] > 0], .5):.2f} ms")
    check(longest(out) < 25, f"longest frame of the program {longest(out):.1f} ms")


def hand(t, axis):  # Hand::path in hand.cpp.
    if t <= 0:
        return 0
    ease = t*t*(3-2*t) if t < 1 else 1
    return ease*(90*math.sin(t*1.9) + 25*math.sin(t*5.3)) if axis else ease*(260*math.sin(t*1.3) + 110*math.sin(t*3.7))


def stops(runtime):
    """In a game that waits, loads or hangs. The benchmark turns fast and then rests on frame 540 for a second and a half."""
    out = run(runtime, "stops", "late = on\n", "hold", 540, "--from", 360, DXMT_IDV_LATE_DUMP=None)
    rows = pictures(out)
    last = max(r["frame"] for r in rows)
    end = [r for r in rows if r["frame"] == last]
    time_drawn = 1000*(end[-1]["show"]-end[0]["show"])
    steps = [a["turned"]-b["turned"] for a, b in zip(end, end[1:])]
    check(time_drawn < 100, f"the last frame is drawn {len(end)} times in {time_drawn:.0f} ms, then nothing more")
    turned = " ".join(f"{r['turned']:.2f}" for r in end)
    check(end[-1]["turned"] == 0 and end[-1]["ahead"] == 0, f"the last picture is the frame as it is; turned by {turned} degrees before")
    check(max(steps, default=0) < 1.5, f"the way back in steps of {max(steps, default=0):.2f} degrees at most")


def mouse(runtime, way):
    if way == "off":
        rows = pictures(run(runtime, "mouse-off", "late = on\n", "bench", "--runs", 1, "--mouse", "raw"))
        return check(len(rows) > 500 and max(r["noted"] for r in rows) == 0, f"late_mouse off: {len(rows)} pictures while the hand moves, {max(r['noted'] for r in rows):.0f} movements were asked for")
    out = run(runtime, f"mouse-{way}", "late = on\nlate_mouse = on\n", "bench", "--runs", 1, "--mouse", way)
    rows = pictures(out)
    frames = list(csv.DictReader((out / "mouse.csv").open()))
    start = float(frames[0]["start"])
    angles = lambda t: (2.2 - .0011*hand((t-start)/1000, 0), min(.5, max(-.7, -.2 - .0011*hand((t-start)/1000, 1))))
    used = [r for r in rows if r["x"] or r["y"] or r["z"]]
    clock = at([r["looked"]/1000 - r["encoded"] for r in rows], .5) + .0002  # Wine's clock against the display's.

    def miss(r, back):
        yaw, pitch = angles(r["looked"]-back)
        return math.degrees(math.hypot(math.remainder(math.atan2(r["x"], r["z"]) - yaw, 2*math.pi)*math.cos(pitch), math.asin(min(1, max(-1, r["y"]))) - pitch))

    if way == "other":
        return check(not used, f"movement from another program: {len(used)} of {len(rows)} pictures are turned by it")
    back = min(range(30), key=lambda ms: at([miss(r, ms) for r in used], .5))
    errors = [miss(r, back) for r in used]
    seen = at([1000*(r["presented"]+clock) - r["looked"] for r in used if r["presented"] > 0], .5)
    ages, first = [], {}
    for r in rows:
        if r["presented"] > 0:
            first.setdefault(int(r["frame"]), r)
    for r in first.values():  # The program's own camera of that frame. `start` is taken in the Present before, right after that frame's look.
        begun = (r["start"]+clock)*1000
        read = next((float(f["time"]) for f in frames if float(f["time"]) > begun+1), None)
        if read and read-begun < 25:
            ages.append(1000*(r["presented"]+clock) - read)
    print(f"{len(used)} of {len(rows)} pictures with the mouse. Camera on the display: {back+seen:.0f} ms old, the program's own {at(ages, .5):.0f} ms, and one refresh more in its second picture")
    check(len(used) > .7*len(rows), "the mouse is understood and used")
    check(at(errors, .5) < .05 and at(errors, .95) < .15, f"{at(errors, .5):.3f} / {at(errors, .95):.3f} degrees beside the hand (50, 95%)")
    check(back+seen < at(ages, .5), "newer than the program's own camera")


def whole(runtime):
    size = "--whole", "--size", "1512x982", "--mouse", "raw"  # Without an own window in front the system goes on putting pictures together.
    pace(runtime, *size)
    straight(OUT / ("pace" + "".join(size)))
    switch(runtime, *size)
    straight(OUT / ("switch" + "".join(size)))


def straight(out):
    """Whether the run was in the case this test is for: the display shows the pictures straight, and they are told a time."""
    rows = pictures(out)
    check(sum(r["timed"] for r in rows) > .6*len(rows), f"{sum(r['timed'] for r in rows):.0f} of {len(rows)} pictures were told a time")


def switch(runtime, *how):
    turns = [0]

    def turn(settings):
        time.sleep(2.6)
        turns[0] += 1
        settings.write_text(f"late = {'off' if turns[0] % 2 else 'on'}\n")

    for name, more in (("switch", {}), ("slow", {"DXMT_IDV_LATE_SLOW": 80})):  # Every 20th picture needs 80 ms between the last look and handing over.
        out = run(runtime, name + "".join(how), "late = on\n", "bench", "--runs", 2, *how, meanwhile=turn, **more)
        log = said(out)
        times = log.count("on"), log.count("off")
        check(min(times) > 1 and longest(out) < (120 if more else 25), f"{name}: on {times[0]} times, off {times[1]} times, longest frame of the program {longest(out):.1f} ms, {log.count('a frame is left out, a late picture is still on its way')} times a frame was left out")
        rows = table(out)
        free = [r["show"] for r in rows if r["frame"] == 0]  # The layer went back to DXMT at this moment.
        after = [(r["timed"], 1000*(r["presented"]-f)) for f in free for r in rows if r["frame"] > 0 and r["encoded"] < f < r["presented"]-.001]
        check(len(free) >= times[1], f"{name}: the layer went back {len(free)} times")
        if any(r["timed"] for r in rows):
            check(not any(t for t, _ in after), f"{name}: {sum(t for t, _ in after):.0f} pictures that were told a time were seen after that")
        # One without a time is in the layer's own queue by then. DXMT's next one comes behind it, and is not in this table: nothing is proven for these.
        print(f"      {name}: {sum(not t for t, _ in after)} without a time were seen after that, up to {max((ms for t, ms in after if not t), default=0):.1f} ms")
        order = sorted((r for r in pictures(out) if r["presented"] > 0), key=lambda r: r["presented"])
        back = [(a, b) for a, b in zip(order, order[1:]) if b["frame"] < a["frame"]]
        openings = sum(b["frame"] == 1 and b["presented"]-a["presented"] > .5 for a, b in back)  # Each one counts from 1.
        check(openings == len(back) and openings > 1, f"{name}: no older frame after a newer one, in {openings+1} openings")
    held = [re.search(r"held by (\d+) references", (o / "out.txt").read_text())[1] for o in (run(runtime, "held-off", "late = off\n", "hold", 300, *how), run(runtime, "held-on", "late = on\n", "hold", 300, *how))]
    check(held[0] == held[1], f"at the end the device is held by {held[0]} references without the late camera and by {held[1]} with it")


def trouble(runtime):
    """While nobody sees the window, or it changes, a frame may not take longer than without the late camera."""
    for pace in ("60", "display"):
        lengths = []
        for how in ("off", "on"):
            rows = list(csv.DictReader((run(runtime, f"trouble-{pace}-{how}", f"late = {how}\n", "bench", "--runs", 1, "--trouble", "--pace", pace) / "frames.csv").open()))
            lengths.append((max(float(r["interval_ms"]) for r in rows), sum(float(r["interval_ms"]) > 25 for r in rows)))
        check(lengths[1][0] < lengths[0][0]+100 and lengths[1][1] <= lengths[0][1]+6, f"trouble, pace {pace}: longest frame {lengths[0][0]:.0f} ms without, {lengths[1][0]:.0f} ms with the late camera, over 25 ms {lengths[0][1]} and {lengths[1][1]}")



if __name__ == "__main__":
    words = sys.argv[1:]
    LOCK = []
    if "--lock" in words:
        i = words.index("--lock")
        LOCK = shlex.split(words[i+1])
        del words[i:i+2]
    if len(words) < 2 or words[1] not in ("off", "interface", "light", "picture", "pace", "mouse", "stops", "switch", "whole", "trouble") or not Path(words[0]).is_absolute():
        sys.exit(__doc__)
    unlocked()
    runtime, what, *rest = words
    if what == "off":
        off(runtime, *rest)
    elif what == "picture":
        picture(runtime, [int(n) for n in rest] or [240, 300, 520, 540])
    else:
        globals()[what](runtime, *rest)
    sys.exit(1 if problems else 0)
