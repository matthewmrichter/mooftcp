#!/usr/bin/env python3
"""scripts/mkvers.py: version strings, the packed 'vers' bytes, development versions from git, the generated
files. ctest runs it."""
import contextlib
import importlib.util
import io
import os
import shutil
import subprocess
import tempfile
import unittest

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("mkvers", os.path.join(here, "..", "scripts", "mkvers.py"))
mk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mk)


class Packing(unittest.TestCase):
    def test_releases_as_shipped(self):
        self.assertEqual(mk.packed("1.2"), [0x01, 0x20, 0x80, 0x00])      # what moofcdev.r had by hand
        self.assertEqual(mk.packed("1.0"), [0x01, 0x00, 0x80, 0x00])

    def test_rc_is_beta(self):                                             # 1.0rc1 = 0x01006001 (test_inst_exec VNEW)
        self.assertEqual(mk.packed("1.0rc1"), [0x01, 0x00, 0x60, 0x01])
        self.assertEqual(mk.packed("1.4b2"), [0x01, 0x40, 0x60, 0x02])

    def test_bcd_major_and_nibbles(self):
        self.assertEqual(mk.packed("10.3.7"), [0x10, 0x37, 0x80, 0x00])
        self.assertEqual(mk.packed("1.2.1d6"), [0x01, 0x21, 0x20, 0x06])
        self.assertEqual(mk.packed("0.1a255"), [0x00, 0x10, 0x40, 0xFF])

    def test_order_matches_the_installer(self):                            # it compares the 4 bytes as one number
        seq = ["1.2", "1.2.1d1", "1.2.1d6", "1.2.1a1", "1.2.1b3", "1.2.1rc4", "1.2.1", "1.3d1", "1.3", "2.0"]
        nums = [int.from_bytes(bytes(mk.packed(v)), "big") for v in seq]
        self.assertEqual(nums, sorted(nums))
        self.assertEqual(len(set(nums[:-1])), len(nums) - 1)

    def test_refused(self):
        for v in ["", "1", "1.10", "100.0", "1.2.3.4", "1.3x", "1.3rc", "1.3b0", "1.3b256", "v1.3", "1.3 ", "1.3-b1"]:
            with self.assertRaises(ValueError, msg=v):
                mk.parse(v)


def git(repo, *args):
    subprocess.run(["git", "-C", repo] + list(args), check=True, capture_output=True,
                   env=dict(os.environ, GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@t", GIT_COMMITTER_NAME="t",
                            GIT_COMMITTER_EMAIL="t@t", GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_SYSTEM=os.devnull))


@unittest.skipUnless(shutil.which("git"), "no git")
class Development(unittest.TestCase):
    def setUp(self):
        self.repo = tempfile.mkdtemp()
        git(self.repo, "init", "-q")
        self.n = 0

    def tearDown(self):
        shutil.rmtree(self.repo)

    def commit(self, k=1):
        for _ in range(k):
            self.n += 1
            with open(os.path.join(self.repo, "f"), "w") as f:
                f.write(str(self.n))
            git(self.repo, "add", "f")
            git(self.repo, "commit", "-q", "-m", str(self.n))

    def test_no_tag(self):
        self.commit()
        self.assertEqual(mk.dev_version(self.repo), ("0.0d0", "0.0d0 (unknown)"))

    def test_not_a_repo(self):
        d = tempfile.mkdtemp()
        try:
            self.assertEqual(mk.dev_version(d)[0], "0.0d0")
        finally:
            os.rmdir(d)

    def test_after_release_tag(self):
        self.commit(); git(self.repo, "tag", "v1.2"); self.commit(6)
        short, long_ = mk.dev_version(self.repo)
        self.assertEqual(short, "1.2.1d6")
        self.assertRegex(long_, r"^1\.2\.1d6 \([0-9a-f]{7}\)$")
        with open(os.path.join(self.repo, "f"), "w") as f:                 # uncommitted change
            f.write("x")
        self.assertTrue(mk.dev_version(self.repo)[1].endswith("+)"))

    def test_on_the_tag_and_prerelease_tags_skipped(self):
        self.commit(); git(self.repo, "tag", "v1.2")
        self.assertEqual(mk.dev_version(self.repo)[0], "1.2.1d1")         # stage number at least 1
        self.commit(2); git(self.repo, "tag", "v1.3b1"); self.commit()     # a beta tag is not a base
        self.assertEqual(mk.dev_version(self.repo)[0], "1.2.1d3")

    def test_carry(self):
        self.commit(); git(self.repo, "tag", "v1.9.9"); self.commit()
        self.assertEqual(mk.dev_version(self.repo)[0], "2.0.0d1")
        self.commit(300)
        self.assertEqual(mk.dev_version(self.repo)[0], "2.0.0d255")       # capped


class Files(unittest.TestCase):
    def run_main(self, *argv):
        old = mk.sys.argv
        mk.sys.argv = ["mkvers.py"] + list(argv)
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                mk.main()
        finally:
            mk.sys.argv = old

    def test_release_files_and_no_rewrite(self):
        d = tempfile.mkdtemp()
        try:
            self.run_main(d, "1.3")
            r = open(os.path.join(d, "mt_version.r")).read()
            h = open(os.path.join(d, "mt_version.h")).read()
            self.assertIn('#define MT_VERS_STR "1.3"', r)
            self.assertIn('#define MT_VERS_LONG "1.3"', r)
            self.assertIn("#define MT_VERS_BYTES 0x01, 0x30, 0x80, 0x00", r)
            self.assertIn('#define MT_VERS_STR "1.3"', h)
            self.assertNotIn("MT_VERS_BYTES", h)
            p = os.path.join(d, "mt_version.r")
            os.utime(p, (1, 1))
            self.run_main(d, "1.3")                                        # unchanged: not rewritten (no rebuild)
            self.assertEqual(os.stat(p).st_mtime, 1)
            self.run_main(d, "1.3.1")
            self.assertNotEqual(os.stat(p).st_mtime, 1)
        finally:
            shutil.rmtree(d)

    def test_bad_release_version_writes_nothing(self):
        d = tempfile.mkdtemp()
        try:
            with self.assertRaises(SystemExit):
                self.run_main(d, "1.10")
            self.assertEqual(os.listdir(d), [])
        finally:
            shutil.rmtree(d)


if __name__ == "__main__":
    unittest.main()
