"""Offline tests for the stable upgrade distribution contract."""
from pathlib import Path
from tempfile import TemporaryDirectory
import base64
import json
import os
import unittest
from unittest.mock import patch
import zipfile
import release
import publish_feed


class StableReleaseContract(unittest.TestCase):
    def test_public_metadata_retries_only_json(self):
        from verify_update_feed import ENDPOINTS, verify, metadata
        expected = dict(version="v2.4.2", size=12, name="a.exe", sha256="a"*64, url="https://example.invalid/a.exe")
        asset = dict(name="a.exe", size=12, state="uploaded", digest="sha256:"+"a"*64,
                     browser_download_url=expected["url"])
        live = dict(tag_name="v2.4.2", draft=False, prerelease=False, assets=[asset])
        requests = []
        def fetch(url):
            requests.append(url)
            self.assertIn(url, ENDPOINTS)
            self.assertTrue(url.endswith("/latest.json"))
            return dict(expected, size=0) if len(requests) == 1 else expected
        verify(expected, fetch, lambda route: live, lambda t: None)
        self.assertEqual(requests, list(ENDPOINTS)*2)
        with self.assertRaises(RuntimeError):
            verify(expected, lambda u: {}, lambda r: live, lambda t: None)
        with self.assertRaises(ValueError):
            verify(expected, fetch, lambda r: dict(live, tag_name="v2.5.0"))
        with self.assertRaises(ValueError):
            metadata(expected["url"])

    def test_feed_publishes_only_verified_stable_metadata(self):
        with TemporaryDirectory() as folder:
            output = Path(folder)
            for file in ("Qingkuai-v2.4.2-Setup-x64.exe", release.SETUP_ALIAS):
                (output / file).write_bytes(b"MZ test fixture")
            payload = release.update_manifest("2.4.2", output)
            (output / "latest.json").write_bytes(payload)
            data = json.loads(payload)
            asset = dict(name=data["name"], state="uploaded", browser_download_url=data["url"],
                         size=data["size"], digest="sha256:" + data["sha256"])
            latest = dict(tag_name=data["version"], draft=False, prerelease=False, assets=[asset])
            def current(version):
                return dict(content=base64.b64encode(json.dumps({"version": version}).encode()).decode(), sha="old")
            stored = current("v2.4.1")
            writes = []

            def api(path, body=None):
                if path == "releases/latest":
                    return latest
                if body is None:
                    self.assertIn(path, ("contents/latest.json?ref=updates", "contents/latest.json?ref=new"))
                    return stored
                self.assertEqual(path, "contents/latest.json")
                self.assertEqual(body["branch"], "updates")
                self.assertEqual(body["sha"], stored["sha"])
                writes.append(path)
                stored.update(content=body["content"], sha="new")
                return {"commit": {"sha": "new"}}

            for changes in (dict(prerelease=True), dict(draft=True), dict(tag_name="v2.4.3"),
                            dict(assets=[]), dict(assets=[dict(asset, size=1)]),
                            dict(assets=[dict(asset, digest="sha256:" + "0" * 64)])):
                with patch.dict(latest, changes), self.assertRaises(ValueError):
                    publish_feed.publish("2.4.2", output, api)
            for prior in ("v2.4.2", "v2.4.3"):
                with patch.dict(stored, current(prior)), self.assertRaises(ValueError):
                    publish_feed.publish("2.4.2", output, api)
            self.assertFalse(writes)
            publish_feed.publish("2.4.2", output, api)
            publish_feed.publish("2.4.2", output, api)
            self.assertEqual(len(writes), 1)
            self.assertEqual(base64.b64decode(stored["content"]), payload)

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
            feed = output / "latest.json"
            with self.assertRaisesRegex(ValueError, "latest.json"):
                release.verify_release(version, output)
            feed.write_bytes(release.update_manifest(version, output))
            data = json.loads(feed.read_bytes())
            self.assertEqual(data["size"], len(b"preview fixture"))
            self.assertEqual(data["sha256"], release.digest(output / release.SETUP_ALIAS))
            self.assertEqual(data["url"], "https://github.com/GalokPeng/light-block-desktop/releases/download/v2.0.0/Qingkuai-Setup-x64.exe")
            feed.write_text(json.dumps(dict(data, version="v2.0.1")))
            with self.assertRaisesRegex(ValueError, "latest.json"):
                release.verify_release(version, output)
            (output / release.SETUP_ALIAS).write_bytes(b"changed fixture")
            with self.assertRaisesRegex(ValueError, "alias"):
                release.update_manifest(version, output)
            (output / release.SETUP_ALIAS).write_bytes(b"preview fixture")
            feed.write_bytes(release.update_manifest(version, output))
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
