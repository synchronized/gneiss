# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import release


class ReleaseTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.addCleanup(os.chdir, Path.cwd())
        os.chdir(tmp.name)
        subprocess.run(["git", "init", "-q"], check=True)
        Path("tracked").write_text("original")
        subprocess.run(["git", "add", "tracked"], check=True)
        subprocess.run(["git", "-c", "user.name=fixture", "-c", "user.email=test@example.org",
                        "commit", "-qm", "fixture"], check=True)
        self.sha = release.output("git", "rev-parse", "HEAD")
        Path("tracked").write_text("changed")
        self.info = release.identity("v1.0.0", self.sha, "123")
        self.path = Path("files")
        self.trusted = release.create(self.path, self.info)

    def test_committed_source_only(self):
        source, _, _ = release.verify(self.path, self.info, self.trusted)
        with tarfile.open(source) as tar:
            self.assertEqual(tar.extractfile("gneiss/tracked").read(), b"original")
        with self.assertRaises(ValueError):
            release.create(Path("invalid"), dict(self.info, commit="0" * 40))

    def test_identity_and_bytes(self):
        for field in ("commit", "run", "tag"):
            with self.assertRaises(ValueError):
                release.verify(self.path, dict(self.info, **{field: "other"}), self.trusted)
        for name in (release.MANIFEST, self.info["source"], release.SUMS):
            path = self.path / name
            original = path.read_bytes()
            path.write_bytes(original + b"x")
            with self.assertRaises(ValueError):
                release.verify(self.path, self.info, self.trusted)
            path.write_bytes(original)
        (self.path / "extra").touch()
        with self.assertRaises(ValueError):
            release.verify(self.path, self.info, self.trusted)

    def test_ref_checks(self):
        refs = f"{self.sha}\trefs/heads/main\n{'b'*40}\trefs/tags/v1.0.0\n"
        with patch.object(release, "output", return_value=refs), self.assertRaises(ValueError):
            release.check_refs(self.info)
        refs += f"{self.sha}\trefs/tags/v1.0.0^{{}}\n"
        with patch.object(release, "output", return_value=refs):
            release.check_refs(self.info)
        with patch.object(release, "output", return_value=refs.replace(self.sha, "f"*40, 1)):
            with self.assertRaises(ValueError):
                release.check_refs(self.info)
            release.check_refs(self.info, require_main=False)

    def test_run(self):
        run = dict(path=".github/workflows/verify.yml", event="workflow_dispatch",
                   head_sha=self.sha, status="completed", conclusion="success")
        with patch.object(release, "output", return_value=json.dumps(run)):
            release.check_run(self.info)
        for key in run:
            with patch.object(release, "output", return_value=json.dumps({**run, key: "wrong"})):
                with self.assertRaises(ValueError):
                    release.check_run(self.info)

    def test_download_audit(self):
        def fake_gh(args, check):
            self.assertTrue(check)
            if args[2] == "download":
                folder = Path(args[-1])
                shutil.copytree(self.path, folder)
                if args[1] == "release":
                    (folder / release.MANIFEST).write_bytes(b"damaged")
            else:
                self.assertEqual(args[:3], ["gh", "release", "create"])
                self.assertIn("--verify-tag", args)
                self.assertEqual(release.digest(Path(args[-1])), self.trusted)

        with patch.object(release, "check_run"), patch.object(release, "check_refs"), \
                patch.object(release, "output", return_value="") as tags, \
                patch.object(subprocess, "run", side_effect=fake_gh) as command:
            release.deliver("preflight", self.info, self.trusted, None)
            self.assertEqual(command.call_count, 1)
            with self.assertRaisesRegex(ValueError, "SHA-256"):
                release.deliver("publish", self.info, self.trusted, Path("tracked"))
            self.assertEqual(command.call_count, 4)
            tags.return_value = self.info["tag"]
            with self.assertRaisesRegex(ValueError, "已有"):
                release.deliver("publish", self.info, self.trusted, Path("tracked"))
            self.assertEqual(command.call_count, 5)
