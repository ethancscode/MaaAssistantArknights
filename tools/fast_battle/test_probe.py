"""Offline tests for probe.py. Nothing here talks to the emulator."""
import base64
import contextlib
import io
import json
import os
import struct
import sys
import tempfile
import time
import unittest
import zlib
from unittest import mock

import probe

DEV = probe.Device(max_contacts=10, max_x=720, max_y=1280, pressure=0, orientation=1)


def image(width, height, rgb=(0, 0, 0)):
    return probe.Image(width, height, bytes((*rgb, 255)) * (width * height))


def paint(img, x, y, w, h, rgb):
    data = bytearray(img.rgba)
    for row in range(y, y + h):
        for col in range(x, x + w):
            i = (row * img.width + col) * 4
            data[i:i + 3] = bytes(rgb)
    return probe.Image(img.width, img.height, bytes(data))


class Mapping(unittest.TestCase):
    def test_orientation_1(self):
        self.assertEqual(probe.to_device(1200, 50, DEV), (670, 1200))
        self.assertEqual(probe.to_device(0, 0, DEV), (720, 0))

    def test_orientation_3(self):
        dev = DEV._replace(orientation=3)
        self.assertEqual(probe.to_device(1200, 50, dev), (50, 80))

    def test_scaled_device(self):
        dev = DEV._replace(max_x=1440, max_y=2560)
        self.assertEqual(probe.to_device(100, 200, dev), (1040, 200))

    def test_other_orientation_is_an_error(self):
        with self.assertRaisesRegex(probe.ProbeError, "orientation"):
            probe.to_device(1, 1, DEV._replace(orientation=0))

    def test_off_screen_is_an_error(self):
        with self.assertRaises(probe.ProbeError):
            probe.to_device(1281, 10, DEV)


class Parsing(unittest.TestCase):
    def test_header_with_crlf(self):
        lines = ["v 1\r\n", "^ 10 720 1280 0\r\n"]
        self.assertEqual(probe.parse_header(lines[1]), (10, 720, 1280, 0))
        self.assertIsNone(probe.parse_header(lines[0]))

    def test_orientation(self):
        self.assertEqual(probe.parse_orientation("  SurfaceOrientation: 1\r\n"), 1)
        with self.assertRaises(probe.ProbeError):
            probe.parse_orientation("nothing")

    def test_orientation_takes_the_last_entry_as_maa_does(self):
        text = "  SurfaceOrientation: 0\r\n  other\r\n  SurfaceOrientation: 1\r\n"
        self.assertEqual(probe.parse_orientation(text), 1)

    def test_screencap_12_and_16_byte_headers(self):
        pixels = bytes(range(24))
        for header in (struct.pack("<3I", 3, 2, 1), struct.pack("<4I", 3, 2, 1, 0)):
            img = probe.parse_screencap(header + pixels)
            self.assertEqual((img.width, img.height, img.rgba), (3, 2, pixels))

    def test_screencap_bad_length(self):
        with self.assertRaises(probe.ProbeError):
            probe.parse_screencap(struct.pack("<3I", 3, 2, 1) + bytes(10))
        with self.assertRaises(probe.ProbeError):
            probe.parse_screencap(b"error: device offline")

    def test_png(self):
        img = paint(image(3, 2), 1, 0, 1, 1, (9, 8, 7))
        png = probe.png_bytes(img)
        self.assertEqual(png[:8], b"\x89PNG\r\n\x1a\n")
        chunks, pos = {}, 8
        while pos < len(png):
            size, = struct.unpack(">I", png[pos:pos + 4])
            kind, body = png[pos + 4:pos + 8], png[pos + 8:pos + 8 + size]
            crc, = struct.unpack(">I", png[pos + 8 + size:pos + 12 + size])
            self.assertEqual(crc, zlib.crc32(kind + body))
            chunks[kind] = body
            pos += 12 + size
        self.assertEqual(struct.unpack(">2I5B", chunks[b"IHDR"]), (3, 2, 8, 6, 0, 0, 0))
        rows = zlib.decompress(chunks[b"IDAT"])
        self.assertEqual(rows, b"\0" + img.rgba[:12] + b"\0" + img.rgba[12:])


class Compiling(unittest.TestCase):
    def test_tap(self):
        text, ms = probe.compile_steps([{"tap": [1200, 50], "hold": 34}], DEV)
        self.assertEqual(text, "d 0 670 1200 0\nc\nw 34\nu 0\nc\n")
        self.assertEqual(ms, 34)

    def test_pause_step_releases_are_exactly_the_gap_apart(self):
        text, ms = probe.compile_steps(probe.pause_step(67, 20), DEV)
        self.assertEqual(
            text,
            "d 0 670 1200 0\nc\nw 20\nu 0\nc\nw 47\n"
            "d 0 670 1200 0\nc\nw 20\nu 0\nc\n")
        self.assertEqual(ms, 87)

    def test_pause_step_cuts_long_hold_to_half_the_gap(self):
        text, _ = probe.compile_steps(probe.pause_step(34, 50), DEV)
        self.assertEqual([l for l in text.splitlines() if l[0] == "w"],
                         ["w 17", "w 17", "w 17"])

    def test_wait_and_pause(self):
        text, ms = probe.compile_steps([{"wait": 100}, {"pause": True}], DEV)
        self.assertEqual(text, "w 100\nd 0 670 1200 0\nc\nw 50\nu 0\nc\n")
        self.assertEqual(ms, 150)

    def test_swipe(self):
        step = {"swipe": [100, 100, 400, 300], "duration": 12, "hold_end": 30}
        text, ms = probe.compile_steps([step], DEV)
        lines = text.splitlines()
        self.assertEqual(lines[0], "d 0 620 100 0")
        moves = [l for l in lines if l.startswith("m ")]
        self.assertEqual(moves[-1], "m 0 420 400 0")
        self.assertEqual(sum(int(l[2:]) for l in lines if l.startswith("w ")), 42)
        self.assertEqual(lines[-3:], ["w 30", "u 0", "c"])
        self.assertEqual(ms, 42)

    def test_bad_steps(self):
        for steps in ([{"jump": 1}], [{"tap": [1]}], [{"wait": -1}], {"tap": [1, 1]},
                      [{"tap": [1, 1], "wait": 5}], [{"pause": False}],
                      [{"tap": [1, 1], "hodl": 5}]):
            with self.subTest(steps=steps), self.assertRaises(probe.ProbeError):
                probe.compile_steps(steps, DEV)


class Pictures(unittest.TestCase):
    def test_bar_fill(self):
        img = paint(image(20, 10), 2, 4, 5, 2, (255, 255, 255))
        self.assertEqual(probe.bar_fill(img, (2, 3, 10, 4), 128), 0.5)

    def test_bar_outside_image_is_an_error(self):
        with self.assertRaises(probe.ProbeError):
            probe.bar_fill(image(20, 10), (15, 0, 10, 4), 128)

    def test_bar_change_and_wrap(self):
        self.assertAlmostEqual(probe.bar_change(0.2, 0.35), 0.15)
        self.assertAlmostEqual(probe.bar_change(0.95, 0.05), 0.10)
        self.assertAlmostEqual(probe.bar_change(0.50, 0.49), -0.01)

    def test_pause_check(self):
        screen = paint(image(1280, 720), 1190, 35, 30, 30, (240, 240, 240))
        ref = probe.crop(screen, probe.PAUSE_AREA)
        self.assertLess(probe.difference(ref, probe.crop(screen, probe.PAUSE_AREA)), 1)
        other = probe.crop(image(1280, 720), probe.PAUSE_AREA)
        self.assertGreater(probe.difference(ref, other), probe.PAUSE_LIMIT)

    def test_statistics(self):
        stats = probe.statistics([0.1, 0.1, 0.2])
        self.assertAlmostEqual(stats["mean"], 0.4 / 3)
        self.assertEqual((stats["min"], stats["max"]), (0.1, 0.2))
        self.assertEqual(stats["histogram"], [(0.1, 2), (0.2, 1)])


class Measuring(unittest.TestCase):
    def frame(self, columns, paused=True):
        img = image(1280, 720)
        if paused:
            img = paint(img, 1190, 35, 30, 30, (240, 240, 240))
        return paint(img, 100, 500, columns, 2, (255, 255, 255)) if columns else img

    def run_measure(self, frames, count):
        ref = probe.crop(self.frame(0), probe.PAUSE_AREA)
        steps, rows = [], []
        frames = iter(frames)
        probe.measure(lambda: next(frames), lambda: steps.append(1), count, ref,
                      (100, 500, 100, 2), 128, lambda *row: rows.append(row))
        return steps, rows

    def test_records_each_step(self):
        steps, rows = self.run_measure([self.frame(90), self.frame(96), self.frame(2)], 2)
        self.assertEqual(len(steps), 2)
        self.assertEqual([r[0] for r in rows], [1, 2])
        self.assertAlmostEqual(rows[0][1], 0.96)
        self.assertAlmostEqual(rows[0][2], 0.06)
        self.assertAlmostEqual(rows[1][2], 0.06)

    def test_stops_before_touching_if_not_paused(self):
        with self.assertRaisesRegex(probe.ProbeError, "not paused"):
            self.run_measure([self.frame(1, paused=False)], 3)

    def test_stops_after_a_step_that_left_the_game_running(self):
        rows = []
        ref = probe.crop(self.frame(0), probe.PAUSE_AREA)
        frames = iter([self.frame(1), self.frame(2, paused=False)])
        steps = []
        with self.assertRaisesRegex(probe.ProbeError, "not paused"):
            probe.measure(lambda: next(frames), lambda: steps.append(1), 3, ref,
                          (100, 500, 100, 2), 128, lambda *row: rows.append(row))
        self.assertEqual((len(steps), rows), (1, []))


def decode_png(png):
    """Read back what png_bytes wrote: its size and RGBA pixels."""
    width, height = struct.unpack(">2I", png[16:24])
    size, = struct.unpack(">I", png[33:37])
    rows = zlib.decompress(png[41:41 + size])
    stride = width * 4 + 1
    return width, height, b"".join(rows[y * stride + 1:(y + 1) * stride] for y in range(height))


class Capturing(unittest.TestCase):
    def screen(self, paused=True, selected="card"):
        # alternating columns, so that every area has some contrast
        data = bytearray(bytes((60, 60, 60, 255, 70, 70, 70, 255)) * (640 * 720))

        def white(x, y, w):
            data[(y * 1280 + x) * 4:(y * 1280 + x + w) * 4] = bytes((245, 245, 245, 255)) * w

        if paused:  # the triangle; two bars otherwise
            for y in range(40, 67):
                white(1191 + (y - 40) * 5 // 26, y, max(32 - abs(y - 53) * 31 // 13, 1))
        else:
            for y in range(40, 67):
                white(1195, y, 8)
                white(1212, y, 8)
        if selected is None:
            for y in range(30, 50):
                data[(y * 1280 + 1075) * 4:(y * 1280 + 1095) * 4] = bytes((255,) * 80)
        if selected == "card":
            white(1043, 583, 118)
        return probe.Image(1280, 720, bytes(data))

    def run_capture(self, img, *argv):
        out, err = io.StringIO(), io.StringIO()
        with mock.patch.object(probe, "adb") as adb, \
                mock.patch.object(probe, "connect") as connect, \
                mock.patch.object(probe, "save") as save, \
                contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            adb.return_value = struct.pack("<3I", img.width, img.height, 1) + img.rgba
            code = probe.main(["capture", *map(str, argv)])
        connect.assert_not_called()
        save.assert_not_called()
        self.assertIn(adb.call_args_list, ([], [mock.call("exec-out", "screencap")]))
        return code, out.getvalue(), err.getvalue(), adb.call_count

    def test_block_is_valid_json_with_the_fields_the_core_reads(self):
        img = paint(self.screen(), 700, 300, 3, 2, (9, 8, 7))
        code, out, err, _ = self.run_capture(img, 699, 300, 5, 4)
        self.assertEqual((code, err), (0, ""))
        until = json.loads(out)["until"]
        self.assertEqual(set(until), {"image", "rect", "threshold", "max_frames"})
        self.assertEqual(until["rect"], [699, 300, 5, 4])
        self.assertEqual((until["threshold"], until["max_frames"]), (0.9, 60))
        self.assertEqual(decode_png(base64.b64decode(until["image"], validate=True)),
                         (5, 4, probe.crop(img, (699, 300, 5, 4))))

    def test_middle_line_can_be_pasted_into_an_action(self):
        _, out, _, _ = self.run_capture(self.screen(), 0, 0, 1280, 1)
        line = out.splitlines()[1]
        action = json.loads('{"type": "Skill", ' + line + "}")
        self.assertEqual(action["until"]["rect"], [0, 0, 1280, 1])

    def test_refuses_areas_off_the_screen_before_asking_the_device(self):
        for area in ((-1, 0, 5, 5), (0, -1, 5, 5), (0, 0, 0, 5), (0, 0, 5, -5),
                     (1276, 0, 5, 5), (0, 716, 5, 5)):
            with self.subTest(area=area):
                code, out, err, calls = self.run_capture(self.screen(), *area)
                self.assertEqual((code, out, calls), (1, "", 0))
                self.assertIn("1280x720", err)
        self.assertEqual(self.run_capture(self.screen(), 1275, 715, 5, 5)[0], 0)

    def test_refuses_areas_without_contrast(self):
        # The same rule as in the core: keep in step with test_fields.cpp.
        def two(first, second):
            return bytes((*first, 255, *second, 255)) * (640 * 720)

        flat = (10, 200, 60)
        for first, second, fine in (
                (flat, flat, False),
                ((100, 100, 100), (101, 101, 101), False),
                ((100, 100, 100), (102, 102, 102), True),
                (flat, (14, 200, 60), True)):
            with self.subTest(first=first, second=second):
                img = probe.Image(1280, 720, two(first, second))
                code, out, err, _ = self.run_capture(img, 40, 30, 30, 40)
                self.assertEqual((code, bool(out)), (0, True) if fine else (1, False))
                self.assertEqual("single colour" in err, not fine)
        self.assertEqual(self.run_capture(self.screen(), 40, 30, 1, 1)[0], 1)

    def test_refuses_another_resolution(self):
        code, out, err, _ = self.run_capture(image(1920, 1080), 0, 0, 5, 5)
        self.assertEqual((code, out), (1, ""))
        self.assertIn("1920x1080", err)

    def test_warnings(self):
        for paused, selected, expected in (
                (True, "card", []),
                (False, "card", ["not paused"]),
                (True, None, ["no card is selected"]),
                (True, "operator", ["an operator is selected"]),
                (False, None, ["not paused", "no card is selected"])):
            with self.subTest(paused=paused, selected=selected):
                code, out, err, _ = self.run_capture(self.screen(paused, selected), 0, 0, 5, 5)
                self.assertEqual((code, len(err.splitlines())), (0, len(expected)))
                self.assertIn("until", json.loads(out))
                for line, text in zip(err.splitlines(), expected):
                    self.assertIn(text, line)
                if selected != "card":
                    # MAA takes a card on cooldown too if there is no other.
                    self.assertIn("else the first card", err)
                    self.assertIn("only if the hotbar is empty", err)


class AdbSettings(unittest.TestCase):
    def command(self, env, found="/tools/adb"):
        with mock.patch.dict(os.environ, env, clear=True), \
                mock.patch.object(probe.shutil, "which", return_value=found) as which:
            return probe.adb_command(), which.call_args.args[0]

    def test_defaults_to_adb_on_path(self):
        self.assertEqual(self.command({"MAA_SERIAL": "host:1"}),
                         (["/tools/adb", "-s", "host:1"], "adb"))

    def test_maa_adb_names_the_program(self):
        env = {"MAA_SERIAL": "host:1", "MAA_ADB": "other-adb"}
        self.assertEqual(self.command(env)[1], "other-adb")

    def test_serial_is_required(self):
        for env in ({}, {"MAA_SERIAL": ""}):
            with self.subTest(env=env), self.assertRaisesRegex(probe.ProbeError, "MAA_SERIAL"):
                self.command(env)

    def test_missing_adb_is_an_error(self):
        with self.assertRaisesRegex(probe.ProbeError, "cannot find adb.*MAA_ADB"):
            self.command({"MAA_SERIAL": "host:1"}, found=None)

    def test_nothing_runs_without_a_serial(self):
        with mock.patch.dict(os.environ, {}, clear=True), \
                mock.patch.object(probe.subprocess, "run") as run, \
                mock.patch("sys.stderr"):
            self.assertEqual(probe.main(["shot"]), 1)
        run.assert_not_called()


class MaaCheck(unittest.TestCase):
    def test_detects_running_maa(self):
        self.assertTrue(probe.maa_listed("MAA.exe   1234 Console  1  90,000 K\r\n"))
        self.assertFalse(probe.maa_listed("INFO: No tasks are running...\r\n"))

    def test_touch_commands_refuse_while_maa_runs(self):
        with mock.patch.object(probe, "maa_running", return_value=True), \
                mock.patch.object(probe, "connect") as connect, \
                mock.patch("sys.stderr"):
            for argv in (["tap", "1", "1"], ["pause-step", "50"],
                         ["measure-step", "50", "--count", "1"]):
                self.assertEqual(probe.main(argv), 1)
        connect.assert_not_called()


FAKE = r"""
import sys
sys.stderr.write("v 1\r\nnote\r\n^ 10 720 1280 0\r\n$ 42\r\n")
sys.stderr.flush()
with open(sys.argv[1], "wb") as out:
    out.write(sys.stdin.buffer.read())
"""


DIES = r"""
import sys
sys.stderr.write("^ 10 720 1280 0\r\n")
sys.stderr.flush()
sys.stdin.buffer.readline()
sys.stderr.write("device offline\r\n")
"""


class FakeMinitouch(unittest.TestCase):
    def test_exit_after_the_write_is_an_error(self):
        mt = probe.Minitouch([sys.executable, "-c", DIES], orientation=1)
        self.addCleanup(mt.close)
        with self.assertRaisesRegex(probe.ProbeError, "state is unknown.*device offline"):
            mt.run([{"tap": [1, 1], "hold": 1000}])

    def test_broken_pipe_is_the_same_error(self):
        mt = probe.Minitouch([sys.executable, "-c", DIES], orientation=1)
        self.addCleanup(mt.close)
        with mock.patch.object(mt.process.stdin, "write", side_effect=BrokenPipeError):
            with self.assertRaisesRegex(probe.ProbeError, "state is unknown"):
                mt.run([{"tap": [1, 1]}])

    def test_header_and_bytes_sent(self):
        with tempfile.TemporaryDirectory() as tmp:
            fake, log = os.path.join(tmp, "fake.py"), os.path.join(tmp, "log")
            with open(fake, "w") as f:
                f.write(FAKE)
            mt = probe.Minitouch([sys.executable, fake, log], orientation=1)
            self.assertEqual(mt.device, DEV)
            start = time.monotonic()
            mt.run([{"tap": [1200, 50], "hold": 30}])
            self.assertGreaterEqual(time.monotonic() - start, 0.03)
            mt.close()
            with open(log, "rb") as f:
                self.assertEqual(f.read(), b"d 0 670 1200 0\nc\nw 30\nu 0\nc\n")

    def test_no_header_is_an_error(self):
        with self.assertRaises(probe.ProbeError):
            probe.Minitouch([sys.executable, "-c", "print('nope')"], orientation=1)


if __name__ == "__main__":
    unittest.main()
