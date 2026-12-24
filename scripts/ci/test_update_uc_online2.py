import io
import os
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import update_uc_online2 as updater


def fixture(swapped=False):
    data = io.BytesIO()
    with zipfile.ZipFile(data, "w") as archive:
        for name, machine in updater.FILES.items():
            blob = bytearray(128)
            blob[:2] = b"MZ"
            struct.pack_into("<I4sH", blob, 60, 64, b"PE\0\0", 0x8664 if swapped else machine)
            struct.pack_into("<H", blob, 86, 0x2000)
            archive.writestr("uc-online2-release/" + name, blob)
        archive.writestr("../other", b"unused")
        archive.writestr("plugins/steam_overlay.dll", b"unused")
    return data.getvalue()


class UpdateTests(unittest.TestCase):
    def test_feed_switch(self):
        older = dict(draft=False, published_at="2026-12-14T12:56:18Z")
        first = dict(draft=False, published_at="2026-12-15T20:59:08Z")
        later = dict(draft=False, published_at="2026-12-16T00:00:00Z", prerelease=True)
        releases = [later, dict(later, draft=True), older, first, dict(later, published_at=None)]
        self.assertEqual(updater.eligible_releases(releases, "LukeWarmSodas/uc-online2"),
                         [first, later])
        self.assertEqual(updater.eligible_releases(releases, "PossumLover/uc-online2"),
                         [older, first, later])

    def test_bundled_plugins_are_updated(self):
        for name in ("plugins/EOS_custom.dll", "plugins/unity_auth_bypass.dll",
                     "plugins/photon_universal.dll", "plugins/overlay_proxy.dll"):
            self.assertEqual(updater.FILES.get(name), 0x8664)

    def test_metadata_uses_release_plugin_checksum(self):
        old = "| `plugins/EOS_custom.dll` | `" + "b" * 64 + "` |"
        original = "Sprout requests example\n\n| File | SHA-256 |\n" + old + "\n"
        release = dict(tag_name="v2", html_url="example")
        updated, table = updater.metadata(
            original, release, "rev",
            {"x86/steam_api.dll": b"new", "plugins/EOS_custom.dll": b"plugin"}, "sha")
        self.assertNotIn(old, updated.decode())
        self.assertIn(updater.digest(b"plugin"), updated.decode())
        self.assertIn(updater.digest(b"new"), table)

    def test_archive(self):
        data = fixture()
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            updater.unpack(data, "sha256:" + "0" * 64)
        bad = fixture(swapped=True)
        with self.assertRaisesRegex(ValueError, "architecture"):
            updater.unpack(bad, "sha256:" + updater.digest(bad))
        self.assertEqual(set(updater.unpack(data, "sha256:" + updater.digest(data))), set(updater.FILES))

    def test_real_git_roundtrip_and_recovery(self):
        git = updater.git
        old = Path.cwd()
        with tempfile.TemporaryDirectory() as tmp:
            os.chdir(tmp)
            try:
                git("init", "-q", "-b", "main")
                git("init", "--bare", "-q", "remote.git")
                git("remote", "add", "origin", str(Path("remote.git").resolve()))
                git("-c", "user.name=Test", "-c", "user.email=test@example.org",
                    "commit", "-q", "--allow-empty", "-m", "base")
                git("push", "-q", "origin", "main")
                git("switch", "-q", "-c", "feature/mod-management")
                root = Path(updater.ROOT)
                for name in updater.FILES:
                    (root / name).parent.mkdir(parents=True, exist_ok=True)
                    (root / name).write_bytes(b"old")
                (root / "LICENSE.md").write_text("license")
                (root / "README.md").write_text("# UC-ONLINE2\n\nSprout requests example\n\n| File | SHA-256 |\n")
                git("add", updater.ROOT)
                git("-c", "user.name=Test", "-c", "user.email=test@example.org", "commit", "-qm", "kit")
                git("push", "-q", "origin", "feature/mod-management")
                git("switch", "-q", "main")
                git("sparse-checkout", "set", "scripts/ci")
                base, sha = updater.fetch_base()
                self.assertEqual(base, "feature/mod-management")
                self.simulate_release(base, sha)
            finally:
                os.chdir(old)

    def simulate_release(self, base, sha):
        archive = fixture()
        tag = "v1.2.3-rc.1"
        url = f"https://github.com/{updater.SOURCE}/releases"
        release = dict(tag_name=tag, id=123, html_url=url + "/tag/" + tag, assets=[
            dict(name=f"uc-online2-{tag}-debug.zip", state="uploaded"),
            dict(name=f"uc-online2-{tag}-release.zip", state="uploaded", size=len(archive),
                 digest="sha256:" + updater.digest(archive), browser_download_url=url + "/download/test")])
        requests = []
        interrupted = [True]

        def fake_api(path, payload=None):
            if "/commits/" in path:
                return {"sha": "a" * 40}
            if payload is None:
                self.assertIn("state=all", path)
                return requests
            if interrupted and interrupted.pop():
                raise RuntimeError("interrupted")
            requests.append(payload)
            return {"html_url": "test PR"}

        with patch.object(updater, "api", fake_api), \
                patch.object(updater.urllib.request, "urlopen", side_effect=lambda *a, **kw: io.BytesIO(archive)):
            with self.assertRaisesRegex(RuntimeError, "interrupted"):
                updater.propose(release, base, sha)
            head = updater.propose(release, base, sha)
            self.assertIsNone(updater.propose(release, base, sha))
        self.assertEqual(len(requests), 1)
        self.assertTrue(requests[0]["draft"])
        self.assertEqual(requests[0]["base"], base)
        self.assertEqual(updater.git("rev-parse", head + "^"), sha)
        actual = updater.git("diff", "--name-only", sha, head).splitlines()
        self.assertEqual(set(actual), {updater.ROOT + "/" + f for f in [*updater.FILES, "README.md"]})
        readme = updater.git("show", head + ":" + updater.ROOT + "/README.md")
        self.assertIn(updater.digest(archive), readme)
        self.assertIn("Sprout requests example", readme)


if __name__ == "__main__":
    unittest.main()
