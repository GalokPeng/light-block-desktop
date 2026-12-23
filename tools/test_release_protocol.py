"""Offline tests for the stable upgrade distribution contract."""
from pathlib import Path
from tempfile import TemporaryDirectory
import json
import os
import unittest
from unittest.mock import patch
import zipfile
import release


class StableReleaseContract(unittest.TestCase):
    def test_only_stable_versions_are_accepted(self):
        self.assertEqual(release.windows_version("2.0.0"), "2.0.0.0")
        for value in ("1.1.0-beta.1", "v2.0.0", "2.0", "2.0.01", "65536.1.0"):
            with self.subTest(value=value), self.assertRaises(ValueError):
                release.components(value)

    def test_stable_progression_ignores_prerelease_tags(self):
        self.assertTrue(release.should_publish("2.0.0", ["v1.0.0", "preview-v9.0.0-beta.1"]))
        self.assertFalse(release.should_publish("2.0.0", ["v2.0.0"]))
        with self.assertRaises(ValueError):
            release.should_publish("2.0.0", ["v2.1.0"])

    def test_preview_alias_incomplete_assets_and_wrong_commits_are_rejected(self):
        version = "2.0.0"
        with TemporaryDirectory(prefix="preview-release-contract-") as folder:
            output = Path(folder)
            names = [f"{release.prefix(version)}-{suffix}" for suffix in ("Setup-x64.exe", "Windows-x64.zip", "source.zip", "ffmpeg-source.zip", "qt-source.zip")]
            names.append(release.SETUP_ALIAS)
            for name in names:
                (output / name).write_bytes(b"preview fixture")
            portable = release.prefix(version) + "-Windows-x64"
            with zipfile.ZipFile(output / (portable + ".zip"), "w") as archive:
                archive.writestr(portable + "/build-info.json", json.dumps(dict(version=version, channel="stable", installer_app_id=release.APP_ID, source_dirty=False, source_commit="a" * 40)))
            manifest = output / f"{release.prefix(version)}-SHA256SUMS.txt"
            manifest.write_text("".join(f"{release.digest(output / name)}  {name}\n" for name in names), encoding="ascii")
            release.verify_release(version, output, expected_commit="a" * 40)
            with self.assertRaises(ValueError):
                release.verify_release(version, output, require_store=True)
            msix = output / f"{release.prefix(version)}-x64.msix"
            msix.write_bytes(b"synthetic Store package")
            with self.assertRaises(ValueError):
                release.verify_release(version, output)
            with manifest.open("a", encoding="ascii") as stream:
                stream.write(f"{release.digest(msix)}  {msix.name}\n")
            release.verify_release(version, output, expected_commit="a" * 40, require_store=True)
            msix.write_bytes(b"changed")
            with self.assertRaises(ValueError):
                release.verify_release(version, output, require_store=True)
            msix.write_bytes(b"synthetic Store package")
            with self.assertRaises(ValueError):
                release.verify_release(version, output, expected_commit="b" * 40)
            (output / "Qingkuai-Preview-Setup-x64.exe").write_bytes(b"must never be distributed as stable")
            with self.assertRaises(ValueError):
                release.verify_release(version, output)
            (output / "Qingkuai-Preview-Setup-x64.exe").unlink()
            manifest.write_text(manifest.read_text(encoding="ascii").splitlines()[0] + "\n", encoding="ascii")
            with self.assertRaises(ValueError):
                release.verify_release(version, output)

    def test_source_identity_matches_isolated_installer(self):
        version = release.read_version()
        self.assertNotIn("-", version)
        installer = (release.ROOT / "installer/LightBlockDesktop.iss").read_text(encoding="utf-8-sig")
        self.assertIn("AppId={" + release.APP_ID, installer)
        self.assertIn("DefaultDirName={localappdata}\\Programs\\Light Block Desktop", installer)
        self.assertEqual(release.EXE_NAME, "轻块桌面.exe")
        self.assertIn(release.EXE_NAME, installer)

    def test_ci_requires_preview_ref_and_exact_trigger_sha(self):
        version, sha = "2.0.0", "a" * 40
        def fake_git(*args):
            return {("rev-parse", "HEAD"): sha, ("branch", "--show-current"): ""}[args]
        env = dict(GITHUB_ACTIONS="true", GITHUB_REF="refs/heads/main", GITHUB_SHA=sha)
        with patch.object(release, "git", fake_git), patch.dict(os.environ, env, clear=True):
            self.assertEqual(release.verify_source_ref(version), sha)
            os.environ["GITHUB_SHA"] = "b" * 40
            with self.assertRaises(ValueError):
                release.verify_source_ref(version)
            os.environ["GITHUB_SHA"] = sha
            os.environ["GITHUB_REF"] = "refs/heads/unreviewed"
            with self.assertRaises(ValueError):
                release.verify_source_ref(version)
            os.environ["GITHUB_REF"] = "refs/tags/v" + version
            self.assertEqual(release.verify_source_ref(version), sha)

    def test_cross_module_regressions_run_in_checks_and_release(self):
        workflows = release.ROOT / ".github" / "workflows"
        for name in ("checks.yml", "release.yml"):
            text = (workflows / name).read_text(encoding="utf-8")
            for gate in ("test.ps1 -SkipBuild", "test_organizer.ps1", "test_wallpaper_library.ps1"):
                self.assertIn(gate, text)
            self.assertNotIn("LIGHTBLOCK_TEST_SCOPE", text)
        checks = (workflows / "checks.yml").read_text(encoding="utf-8")
        self.assertIn("schedule:", checks)
        self.assertIn("test_performance.ps1 -SkipBuild", checks)
        self.assertIn("test_soak.ps1", checks)
        self.assertNotIn("release.ps1", checks)

    def test_every_release_checkout_pins_trigger_sha(self):
        text = (release.ROOT / ".github/workflows/release.yml").read_text(encoding="utf-8")
        self.assertNotIn("ref: ${{ github.ref }}", text)
        blocks = text.split("- uses: actions/checkout@")[1:]
        self.assertEqual(len(blocks), 3)
        for block in blocks:
            self.assertIn("ref: ${{ github.sha }}", block.split("      - ", 1)[0])
        self.assertIn("--latest=true", text)
        self.assertIn("python-v1.0.0", text)


if __name__ == "__main__":
    unittest.main()
