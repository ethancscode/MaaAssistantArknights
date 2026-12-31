import unittest

import lint


def rules(text, added=None):
    return [name for _, name, _ in lint.scan(text, added or set(range(1, text.count("\n") + 2)))]


class Scan(unittest.TestCase):
    def test_flags(self):
        cases = {
            "swallowed error": ["catch (...) {}", "catch (const E& e) {\n  // ignore\n}", "catch { }",
                                "try:\n  f()\nexcept OSError:\n  pass", "make || true",
                                "continue-on-error: true"],
            "silenced check": ["x(); // NOLINT", "#pragma warning(disable : 4100)",
                               "#pragma warning disable CS0168", "import a  # noqa"],
            "skipped test": ["@unittest.skip('later')", "GTEST_SKIP();"],
            "fixed wait": ["sleep(500);", "std::this_thread::sleep_for(1s);", "time.sleep(1)",
                           "await Task.Delay(100);", "  sleep 5"],
            "admitted workaround": ["// HACK: retry", "# workaround for the crash", "// quick fix"],
        }
        for name, texts in cases.items():
            for text in texts:
                with self.subTest(text=text):
                    self.assertEqual(rules(text), [name])

    def test_allows_real_handling(self):
        for text in ("catch (const E& e) { LogError << e.what(); }",
                     "except OSError as e:\n  raise ProbeError(e)", "if (a || trueValue) {}",
                     "hackathon", "sleepy(1)"):
            with self.subTest(text=text):
                self.assertEqual(rules(text), [])

    def test_reason_on_same_line_or_above(self):
        self.assertEqual(rules("sleep(30); // root-cause: the game needs a 30 ms hold"), [])
        self.assertEqual(rules("// root-cause: the game needs a 30 ms hold\nsleep(30);"), [])

    def test_reason_must_be_given_and_close(self):
        self.assertEqual(rules("sleep(30); // root-cause: ok"), ["fixed wait"])
        self.assertEqual(rules("// root-cause: the game needs a hold\n\nsleep(30);"), ["fixed wait"])

    def test_only_added_lines(self):
        self.assertEqual(rules("sleep(1);\nx();", {2}), [])
        self.assertEqual(rules("catch (...) {\n}", {2}), ["swallowed error"])

    def test_line_number(self):
        self.assertEqual(lint.scan("a();\n\n  sleep 5\n", {3}), [(3, "fixed wait", "sleep 5")])


class Diff(unittest.TestCase):
    def test_added_lines(self):
        diff = ("diff --git a/x.cpp b/x.cpp\n--- a/x.cpp\n+++ b/x.cpp\n@@ -1,0 +2,2 @@ f\n+a\n+++ b\n"
                "@@ -9 +11 @@\n-c\n+d\n@@ -20,2 +21,0 @@\n-e\n-f\n"
                "diff --git a/y.py b/y.py\n--- a/y.py\n+++ /dev/null\n@@ -1 +0,0 @@\n-z\n")
        self.assertEqual(lint.added_lines(diff), {"x.cpp": {2, 3, 11}})


class Commits(unittest.TestCase):
    def test_fix_needs_a_cause(self):
        for subject in ("Fix missed deploys", "fix: missed deploys", "ci(tests): fix path", "Fixed it"):
            with self.subTest(subject=subject):
                self.assertTrue(lint.lacks_cause(subject))
                self.assertFalse(lint.lacks_cause(
                    subject + "\n\nRoot cause: the card moves after each deploy."))

    def test_empty_cause(self):
        self.assertTrue(lint.lacks_cause("Fix it\n\nRoot cause: \n\nCo-Authored-By: someone"))

    def test_other_commits(self):
        for subject in ("Add pause tests", "Prefix logs", "Add fixtures"):
            with self.subTest(subject=subject):
                self.assertFalse(lint.lacks_cause(subject))


if __name__ == "__main__":
    unittest.main()
