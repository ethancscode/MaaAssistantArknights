"""Probe how Arknights reacts to touches during a pause. Standard library only.

All coordinates are on the 1280x720 landscape screen. Run with -h for the commands.
"""
import argparse
import base64
import collections
import csv
import json
import os
import queue
import re
import shutil
import struct
import subprocess
import sys
import threading
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
MINITOUCH = os.path.join(HERE, "..", "..", "resource", "minitouch", "x86_64", "minitouch")
REMOTE = "/data/local/tmp/maa_probe_minitouch"
SHOTS = os.path.join(HERE, "shots")
PAUSE_REF = os.path.join(HERE, "pause_ref.bin")

SCREEN_W, SCREEN_H = 1280, 720
PAUSE_BUTTON = (1200, 50)
PAUSE_AREA = (1170, 20, 60, 60)
PAUSE_LIMIT = 12       # mean colour difference (0-255) still counted as paused
DEFAULT_HOLD = 50
SWIPE_INTERVAL = 5     # ms between swipe moves
DP_BAR = (1160, 541, 120, 3)  # read off a screenshot; the right end is assumed
BAR_THRESHOLD = 128
PLAY_ICON = ((1191, 40), (1224, 53), (1196, 66))  # corners, clockwise
PLAY_AREA = (1178, 33, 53, 39)
SPEED_AREA = (1069, 22, 55, 59)
CARD_EDGE = (0, 578, SCREEN_W, 10)  # only a selected card is high enough to reach it
UNTIL_THRESHOLD, UNTIL_MAX_FRAMES = 0.9, 60  # MAA's defaults
SETTLE = 0.4           # seconds for the screen to catch up after a touch

Device = collections.namedtuple("Device", "max_contacts max_x max_y pressure orientation")
Image = collections.namedtuple("Image", "width height rgba")


class ProbeError(Exception):
    pass


# ---- pure logic ----

def to_device(x, y, device):
    """Map a landscape screen point to the touch device, as MAA does."""
    if not (0 <= x <= SCREEN_W and 0 <= y <= SCREEN_H):
        raise ProbeError(f"point ({x}, {y}) is off the {SCREEN_W}x{SCREEN_H} screen")
    x_scale = device.max_y / SCREEN_W
    y_scale = device.max_x / SCREEN_H
    if device.orientation == 1:
        return round(device.max_x - y * y_scale), round(x * x_scale)
    if device.orientation == 3:
        return round(y * y_scale), round(device.max_y - x * x_scale)
    raise ProbeError(f"unsupported screen orientation {device.orientation} (need 1 or 3)")


def parse_header(line):
    match = re.match(r"\^ (\d+) (\d+) (\d+) (\d+)\s*$", line)
    return tuple(map(int, match.groups())) if match else None


def parse_orientation(dumpsys):
    # the last entry, as MAA's MuMuEmulator12 profile does
    found = re.findall(r"SurfaceOrientation:\s*(\d)", dumpsys)
    if not found:
        raise ProbeError("no SurfaceOrientation in 'dumpsys input'")
    return int(found[-1])


def pause_step(gap_ms, hold_ms=DEFAULT_HOLD):
    """Two taps on the pause button whose releases are gap_ms apart."""
    if gap_ms < 2:
        raise ProbeError("the gap must be at least 2 ms")
    hold = min(hold_ms, gap_ms // 2)
    tap = {"tap": list(PAUSE_BUTTON), "hold": hold}
    return [tap, {"wait": gap_ms - hold}, tap]


def _ints(value, count, name):
    if (not isinstance(value, list) or len(value) != count
            or not all(type(v) is int for v in value)):
        raise ProbeError(f"{name} needs {count} whole numbers, got {value!r}")
    return value


def _ms(value, name):
    if type(value) is not int or value < 0:
        raise ProbeError(f"{name} must be a whole number of ms, got {value!r}")
    return value


def compile_steps(steps, device):
    """Turn steps into one minitouch command string and its duration in ms."""
    if not isinstance(steps, list):
        raise ProbeError("a sequence is a JSON list of steps")
    lines, total = [], 0

    def wait(ms):
        nonlocal total
        if ms:
            lines.append(f"w {ms}")
            total += ms

    def touch(kind, x, y):
        dx, dy = to_device(x, y, device)
        lines.extend((f"{kind} 0 {dx} {dy} {device.pressure}", "c"))

    def release():
        lines.extend(("u 0", "c"))

    allowed = {"tap": {"hold"}, "wait": set(), "swipe": {"duration", "hold_end"},
               "pause": set()}
    for step in steps:
        kinds = [k for k in allowed if isinstance(step, dict) and k in step]
        if len(kinds) != 1 or set(step) - {kinds[0]} - allowed[kinds[0]]:
            raise ProbeError(f"bad step: {step!r}")
        kind = kinds[0]
        if kind == "tap":
            touch("d", *_ints(step["tap"], 2, "tap"))
            wait(_ms(step.get("hold", DEFAULT_HOLD), "hold"))
            release()
        elif kind == "wait":
            wait(_ms(step["wait"], "wait"))
        elif kind == "swipe":
            x1, y1, x2, y2 = _ints(step["swipe"], 4, "swipe")
            duration = _ms(step.get("duration", 300), "duration")
            moves = max(1, duration // SWIPE_INTERVAL)
            touch("d", x1, y1)
            for i in range(1, moves + 1):
                wait(duration * i // moves - duration * (i - 1) // moves)
                touch("m", x1 + (x2 - x1) * i / moves, y1 + (y2 - y1) * i / moves)
            wait(_ms(step.get("hold_end", 0), "hold_end"))
            release()
        else:
            if step["pause"] is not True:
                raise ProbeError(f"bad step: {step!r}")
            touch("d", *PAUSE_BUTTON)
            wait(DEFAULT_HOLD)
            release()
    return "".join(line + "\n" for line in lines), total


def parse_screencap(data):
    """Raw screencap: width, height, format (and maybe colour space), then RGBA."""
    if len(data) >= 12:
        width, height, fmt = struct.unpack_from("<3I", data)
        header = len(data) - width * height * 4
        if header in (12, 16) and fmt in (1, 2):
            return Image(width, height, data[header:])
    raise ProbeError(f"unexpected screencap data ({len(data)} bytes): {data[:60]!r}")


def png_bytes(image):
    def chunk(kind, body):
        return (struct.pack(">I", len(body)) + kind + body
                + struct.pack(">I", zlib.crc32(kind + body)))

    stride = image.width * 4
    rows = b"".join(b"\0" + image.rgba[y * stride:(y + 1) * stride]
                    for y in range(image.height))
    ihdr = struct.pack(">2I5B", image.width, image.height, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def crop(image, region):
    x, y, w, h = region
    if not (x >= 0 and y >= 0 and w > 0 and h > 0
            and x + w <= image.width and y + h <= image.height):
        raise ProbeError(f"region {region} is outside the {image.width}x{image.height} image")
    stride = image.width * 4
    return b"".join(image.rgba[row * stride + x * 4:row * stride + (x + w) * 4]
                    for row in range(y, y + h))


def bar_fill(image, region, threshold):
    """Share of columns in the region that have a pixel brighter than threshold."""
    data, width = crop(image, region), region[2]
    lit = 0
    for col in range(width):
        lit += any(sum(data[i:i + 3]) > threshold * 3
                   for i in range(col * 4, len(data), width * 4))
    return lit / width


def bar_change(old, new):
    """Fill gained between two readings; a clear drop means the bar wrapped."""
    change = new - old
    return change + 1 if change < -0.02 else change


def difference(a, b):
    """Mean absolute difference of the colour channels of two RGBA crops."""
    if len(a) != len(b):
        raise ProbeError("pause reference has the wrong size; run calibrate-pause again")
    total = sum(abs(p - q) for c in range(3) for p, q in zip(a[c::4], b[c::4]))
    return total / (len(a) // 4 * 3)


def statistics(values):
    counts = collections.Counter(round(v, 3) for v in values)
    return {"mean": sum(values) / len(values), "min": min(values), "max": max(values),
            "histogram": sorted(counts.items())}


def shows_paused(image):
    """The pause button shows its triangle, judged as shows_play_icon in ScreenCheck.cpp does."""
    left, top, width, _ = PLAY_AREA
    data = crop(image, PLAY_AREA)
    both = either = 0
    for i in range(0, len(data), 4):
        x, y = left + i // 4 % width, top + i // 4 // width
        white = min(data[i:i + 3]) >= 200
        inside = all((x2 - x1) * (y - y1) >= (y2 - y1) * (x - x1)
                     for (x1, y1), (x2, y2) in zip(PLAY_ICON, PLAY_ICON[1:] + PLAY_ICON[:1]))
        both += white and inside
        either += white or inside
    return both >= either * 0.7


def shows_selection(image):
    """What is selected: "card", "operator" or None."""
    # MAA's BattleSpeedButton: the button is greyed out while something is selected.
    data = crop(image, SPEED_AREA)
    bright = sum(0.299 * r + 0.587 * g + 0.114 * b >= 245.5
                 for r, g, b in zip(data[::4], data[1::4], data[2::4]))
    if bright > 160:
        return None
    # A selected card is raised and has a white edge.
    data, width = crop(image, CARD_EDGE), CARD_EDGE[2]
    for row in range(CARD_EDGE[3]):
        run = 0
        for i in range(row * width * 4, (row + 1) * width * 4, 4):
            run = run + 1 if min(data[i:i + 3]) >= 200 else 0
            if run >= 60:
                return "card"
    return "operator"


def check_area(area):
    x, y, w, h = area
    if x < 0 or y < 0 or w <= 0 or h <= 0 or x + w > SCREEN_W or y + h > SCREEN_H:
        raise ProbeError(f"the area {tuple(area)} is not inside {SCREEN_W}x{SCREEN_H}")


def has_contrast(rgba):
    """The same rule as has_contrast in FastFields.cpp, which says why."""
    count = len(rgba) // 4
    spread = 0
    for channel in (rgba[0::4], rgba[1::4], rgba[2::4]):
        spread += count * sum(v * v for v in channel) - sum(channel) ** 2
    return spread >= 3 * count * count


def until_block(image, area):
    """The strategy field that waits until the area looks as it does in this image."""
    check_area(area)
    if (image.width, image.height) != (SCREEN_W, SCREEN_H):
        raise ProbeError(f"the screen is {image.width}x{image.height}, "
                         f"but coordinates in a strategy need {SCREEN_W}x{SCREEN_H}")
    pixels = crop(image, area)
    if not has_contrast(pixels):
        raise ProbeError("the area is almost a single colour, which MAA cannot compare; "
                         "choose one with more detail")
    png = png_bytes(Image(area[2], area[3], pixels))
    return {"until": {"image": base64.b64encode(png).decode(), "rect": list(area),
                      "threshold": UNTIL_THRESHOLD, "max_frames": UNTIL_MAX_FRAMES}}


def block_text(block):
    """Valid JSON whose middle line can be pasted into an action."""
    return "{\n" + json.dumps(block)[1:-1] + "\n}"


def capture_warnings(image):
    warnings = []
    if not shows_paused(image):
        warnings.append("the game is not paused, so the picture may be blurred or already outdated")
    selection = shows_selection(image)
    if selection != "card":
        state = "an operator is selected, not a card" if selection else "no card is selected"
        warnings.append(
            f"{state}. Before it compares, MAA selects the first card from the left that is not on "
            "cooldown, else the first card, which moves the camera and colours the tiles. So this "
            "picture can match only if the hotbar is empty. Pause, tap that card and capture again")
    return warnings


def require_paused(image, reference):
    diff = difference(reference, crop(image, PAUSE_AREA))
    if diff > PAUSE_LIMIT:
        raise ProbeError(f"the game is not paused (pause button differs by {diff:.1f}, "
                         f"limit {PAUSE_LIMIT}); stopping without touching anything more")


def measure(grab, step, count, reference, bar, threshold, record):
    """Step count times, calling record(number, fill, change) after each step."""
    def read():
        image = grab()
        require_paused(image, reference)
        return bar_fill(image, bar, threshold)

    fill = read()
    for number in range(1, count + 1):
        step()
        new = read()
        record(number, new, bar_change(fill, new))
        fill = new


def maa_listed(tasklist_output):
    return "maa.exe" in tasklist_output.lower()


# ---- device ----

def adb_command():
    """The start of every adb call, from the environment."""
    serial = os.environ.get("MAA_SERIAL")
    if not serial:
        raise ProbeError("set MAA_SERIAL to the emulator's adb address, "
                         "for example 127.0.0.1:5555")
    name = os.environ.get("MAA_ADB") or "adb"
    path = shutil.which(name)
    if not path:
        raise ProbeError(f"cannot find adb ({name!r}); set MAA_ADB to its full path")
    return [path, "-s", serial]


def adb(*args):
    result = subprocess.run([*adb_command(), *args], capture_output=True, timeout=30)
    if result.returncode:
        raise ProbeError(f"adb {' '.join(args)} failed: "
                         f"{result.stderr.decode(errors='replace').strip()}")
    return result.stdout


def screenshot():
    return parse_screencap(adb("exec-out", "screencap"))


def maa_running():
    result = subprocess.run(["tasklist", "/FI", "IMAGENAME eq MAA.exe", "/NH"],
                            capture_output=True, check=True, timeout=30)
    return maa_listed(result.stdout.decode(errors="replace"))


class Minitouch:
    """One running minitouch process; each sequence goes to it in a single write."""

    def __init__(self, argv, orientation):
        # minitouch -i prints its header on stderr
        self.process = subprocess.Popen(argv, stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        lines = self.lines = queue.Queue()

        def drain():
            for line in self.process.stdout:
                lines.put(line.decode(errors="replace"))
            lines.put(None)

        self.reader = threading.Thread(target=drain, daemon=True)
        self.reader.start()
        seen = []
        try:
            while True:
                line = lines.get(timeout=10)
                if line is None:
                    break
                seen.append(line.strip())
                header = parse_header(line)
                if header:
                    self.device = Device(*header, orientation)
                    return
        except queue.Empty:
            pass  # root-cause: no header in time is reported by the raise below
        self.close()
        raise ProbeError("minitouch printed no header: " + " | ".join(seen))

    def run(self, steps):
        """Send the steps and wait until the device should have finished them."""
        text, ms = compile_steps(steps, self.device)
        if self.process.poll() is not None:
            raise self.failure()
        try:
            self.process.stdin.write(text.encode())
            self.process.stdin.flush()
        except OSError as error:
            raise self.failure() from error
        # root-cause: minitouch never says when it has finished, so wait out the steps' own length
        time.sleep(ms / 1000 + 0.1)
        if self.process.poll() is not None:
            raise self.failure()

    def failure(self):
        """The error for a minitouch that died, with whatever it last printed."""
        self.reader.join(timeout=1)
        said = []
        while not self.lines.empty():
            line = self.lines.get()
            if line is not None:
                said.append(line.strip())
        return ProbeError("lost minitouch, so the game state is unknown (check the screen): "
                          + (" | ".join(said) or "no output"))

    def close(self):
        try:
            self.process.stdin.close()
            self.process.wait(timeout=5)
        except (OSError, subprocess.TimeoutExpired):
            self.process.kill()
            self.process.wait()
        self.reader.join(timeout=5)
        if not self.reader.is_alive():
            self.process.stdout.close()


def connect():
    orientation = parse_orientation(adb("shell", "dumpsys", "input").decode(errors="replace"))
    adb("push", MINITOUCH, REMOTE)
    adb("shell", "chmod", "700", REMOTE)
    return Minitouch([*adb_command(), "shell", f"{REMOTE} -i"], orientation)


# ---- commands ----

def stamp():
    return time.strftime("%Y%m%d-%H%M%S") + f"-{time.time_ns() // 1_000_000 % 1000:03d}"


def save(path, data):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def load_reference():
    try:
        with open(PAUSE_REF, "rb") as f:
            return f.read()
    except FileNotFoundError:
        raise ProbeError("no pause reference: pause the game and run calibrate-pause") from None


def run_measure(args, minitouch, reference):
    def grab():
        # root-cause: nothing signals that the screen has caught up with the last touch
        time.sleep(SETTLE)
        return screenshot()

    if args.slow:
        require_paused(screenshot(), reference)
        minitouch.run([{"tap": args.slow, "hold": args.hold}])
    path = args.output or os.path.join(SHOTS, f"measure-{stamp()}.csv")
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    changes = []
    print(f"DP bar region {tuple(args.bar)}, brightness threshold {args.threshold}")
    with open(path, "w", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(("step", "fill", "change"))

        def record(number, fill, change):
            changes.append(change)
            writer.writerow((number, f"{fill:.4f}", f"{change:.4f}"))
            f.flush()

        try:
            steps = pause_step(args.gap, args.hold)
            measure(grab, lambda: minitouch.run(steps), args.count, reference,
                    args.bar, args.threshold, record)
        finally:
            if changes:
                stats = statistics(changes)
                print(f"{len(changes)} steps: mean {stats['mean']:.4f}, "
                      f"min {stats['min']:.4f}, max {stats['max']:.4f} (share of bar)")
                for value, count in stats["histogram"]:
                    print(f"  {value:7.3f} {'#' * count} {count}")
            print(path)


def parse_args(argv):
    parser = argparse.ArgumentParser(
        description=__doc__.splitlines()[0],
        epilog="environment: MAA_SERIAL is the emulator's adb address (required); "
               "MAA_ADB is the adb program (default: adb on PATH)")
    commands = parser.add_subparsers(dest="command", required=True)

    def add(name, help_text):
        return commands.add_parser(name, help=help_text)

    def hold(command):
        command.add_argument("--hold", type=int, default=DEFAULT_HOLD, metavar="MS")

    add("shot", "save a screenshot as PNG").add_argument("-o", dest="output", metavar="FILE")
    add("calibrate-pause", "run while paused: remember what paused looks like")
    tap = add("tap", "tap a point")
    tap.add_argument("x", type=int)
    tap.add_argument("y", type=int)
    hold(tap)
    step = add("pause-step", "unpause and pause again")
    step.add_argument("gap", type=int, metavar="GAP_MS")
    hold(step)
    add("sequence", "run a JSON list of steps").add_argument("file")
    capture = add("capture", "print an area as an \"until\" block for a strategy; "
                             "first pause and select the first card that is not on cooldown, "
                             "else the first card")
    for name in ("x", "y", "w", "h"):
        capture.add_argument(name, type=int)
    meas = add("measure-step", "while paused: step repeatedly and watch the DP bar")
    meas.add_argument("gap", type=int, metavar="GAP_MS")
    meas.add_argument("--count", type=int, default=50)
    meas.add_argument("--slow", type=int, nargs=2, metavar=("X", "Y"),
                      help="first tap this hotbar card")
    meas.add_argument("--bar", type=int, nargs=4, default=list(DP_BAR),
                      metavar=("X", "Y", "W", "H"))
    meas.add_argument("--threshold", type=int, default=BAR_THRESHOLD,
                      help="brightness that counts as filled bar")
    meas.add_argument("-o", dest="output", metavar="CSV")
    hold(meas)
    return parser.parse_args(argv)


def run(args):
    if args.command == "shot":
        path = args.output or os.path.join(SHOTS, f"{stamp()}.png")
        save(path, png_bytes(screenshot()))
        print(os.path.abspath(path))
        return
    if args.command == "calibrate-pause":
        save(PAUSE_REF, crop(screenshot(), PAUSE_AREA))
        print(PAUSE_REF)
        return
    if args.command == "capture":
        area = (args.x, args.y, args.w, args.h)
        check_area(area)
        image = screenshot()
        block = until_block(image, area)
        for warning in capture_warnings(image):
            print(f"warning: {warning}", file=sys.stderr)
        print(block_text(block))
        return

    if maa_running():
        raise ProbeError("MAA.exe is running and would fight over input; close it first")
    reference = None
    if args.command == "tap":
        steps = [{"tap": [args.x, args.y], "hold": args.hold}]
    elif args.command == "pause-step":
        steps = pause_step(args.gap, args.hold)
    elif args.command == "sequence":
        with open(args.file, encoding="utf-8-sig") as f:
            steps = json.load(f)
    else:
        reference = load_reference()
        steps = pause_step(args.gap, args.hold)
        if args.slow:
            steps.append({"tap": args.slow})
    # find mistakes before connecting
    compile_steps(steps, Device(10, SCREEN_H, SCREEN_W, 0, 1))

    minitouch = connect()
    try:
        if args.command == "measure-step":
            run_measure(args, minitouch, reference)
        else:
            minitouch.run(steps)
    finally:
        minitouch.close()


def main(argv=None):
    try:
        run(parse_args(argv))
    except (ProbeError, OSError, ValueError, subprocess.SubprocessError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
