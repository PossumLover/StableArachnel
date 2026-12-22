"""Propose verified UC-ONLINE2 release DLLs without running the download."""
import hashlib
import io
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import urllib.request
import zipfile

# Temporary upstream. Set SOURCE back to PossumLover/uc-online2 to resume the fork feed.
SOURCE = "LukeWarmSodas/uc-online2"
# Start at v1.20.23. Scope the cutoff to this feed so switching back is independent.
FIRST_PUBLICATION = {"LukeWarmSodas/uc-online2": "2026-12-15T20:59:08Z"}
TARGET = "PossumLover/StableArachnel"
ROOT = "resources/uc-online2"
FILES = {"x86/steam_api.dll": 0x14C, "x64/steam_api64.dll": 0x8664}
LIMIT = 256 * 1024 * 1024


def git(*args, data=None):
    return subprocess.check_output(["git", *args], input=data).decode().strip()


def api(path, payload=None, paginate=False):
    args = ["gh", "api", "repos/" + path]
    if paginate:
        args.extend(["--paginate", "--slurp"])
    if payload is not None:
        args.extend(["--input", "-"])
    result = json.loads(subprocess.check_output(
        args, input=json.dumps(payload).encode() if payload is not None else None))
    return [item for page in result for item in page] if paginate else result


def digest(data):
    return hashlib.sha256(data).hexdigest()


def unpack(data, checksum):
    if "sha256:" + digest(data) != checksum:
        raise ValueError("Release archive SHA-256 differs from GitHub's asset digest")
    result = {}
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        for path, machine in FILES.items():
            matches = [entry for entry in archive.infolist()
                       if entry.filename.replace("\\", "/") in (path, "uc-online2-release/" + path)]
            if len(matches) != 1 or not 64 <= matches[0].file_size <= 64 * 1024 * 1024:
                raise ValueError(f"Missing, duplicate or oversized release file: {path}")
            dll = archive.read(matches[0])
            offset, = struct.unpack_from("<I", dll, 60)
            if (dll[:2] != b"MZ" or offset + 24 > len(dll)
                    or dll[offset:offset + 4] != b"PE\0\0"
                    or struct.unpack_from("<H", dll, offset + 4)[0] != machine
                    or not struct.unpack_from("<H", dll, offset + 22)[0] & 0x2000):
                raise ValueError(f"Unexpected binary format or architecture: {path}")
            result[path] = dll
    return result


def package(release):
    tag = release["tag_name"]
    names = {f"uc-online2-{tag}-release.zip", "uc-online2-release.zip"}
    assets = [asset for asset in release["assets"]
              if asset["name"] in names and asset["state"] == "uploaded"]
    if len(assets) != 1 or not 0 < assets[0]["size"] <= LIMIT:
        raise ValueError(f"Expected one release ZIP for {tag}")
    asset = assets[0]
    url = asset["browser_download_url"]
    if not url.startswith(f"https://github.com/{SOURCE}/releases/download/"):
        raise ValueError("Unexpected release URL")
    with urllib.request.urlopen(url, timeout=90) as response:
        data = response.read(LIMIT + 1)
    if len(data) != asset["size"]:
        raise ValueError("Release ZIP size mismatch")
    return unpack(data, asset["digest"]), digest(data)


def metadata(original, release, revision, files, checksum):
    tag = release["tag_name"]
    source = f"https://github.com/{SOURCE}"
    # Keep Sprout-specific configuration notes maintained by the launcher team.
    notes = original[original.index("Sprout requests "):original.index("| File |")].strip()
    table = "| File | SHA-256 |\n| --- | --- |\n" + "".join(
        f"| `{name}` | `{digest(data)}` |\n" for name, data in files.items())
    # The locally built plugin is independent of the upstream release ZIP.
    for line in original.splitlines():
        if line.startswith("| `plugins/EOS_custom.dll` |"):
            table += line + "\n"
    text = (f"# UC-ONLINE2\n\nBundled from [{tag}]({release['html_url']}) "
            f"at [`{revision}`]({source}/tree/{revision}). See [LICENSE.md](LICENSE.md).\n\n"
            f"Release archive SHA-256 is `{checksum}`.\n\n{notes}\n\n{table}")
    return text.encode(), table


def fetch_base():
    for base in ("main", "feature/mod-management"):
        git("fetch", "--no-tags", "--depth=1", "origin", "refs/heads/" + base)
        sha = git("rev-parse", "FETCH_HEAD")
        paths = set(git("ls-tree", "-r", "--name-only", sha, ROOT).splitlines())
        if all(f"{ROOT}/{name}" in paths for name in [*FILES, "README.md", "LICENSE.md"]):
            return base, sha
    raise RuntimeError("Cannot locate the bundled UC-ONLINE2 files")


def commit(base_sha, branch, files, tag):
    # Build the commit in the index only. Never check out or execute release files.
    git("read-tree", base_sha)
    for name, data in files.items():
        blob = git("hash-object", "-w", "--stdin", data=data)
        git("update-index", "--add", "--cacheinfo", f"100644,{blob},{ROOT}/{name}")
    tree = git("write-tree")
    ref = "refs/heads/" + branch
    if git("ls-remote", "--heads", "origin", ref):
        # Recover after a successful push followed by an interrupted PR request.
        git("fetch", "--no-tags", "--depth=2", "origin", ref)
        head = git("rev-parse", "FETCH_HEAD")
        if git("rev-parse", head + "^{tree}") != tree:
            raise RuntimeError(f"Refusing to overwrite a different branch: {branch}")
        return head
    head = git("-c", "user.name=github-actions[bot]", "-c",
               "user.email=41898282+github-actions[bot]@users.noreply.github.com",
               "commit-tree", tree, "-p", base_sha, "-m", "Update UC-ONLINE2 to " + tag)
    git("push", "origin", f"{head}:{ref}")
    return head


def propose(release, base, sha):
    tag = release["tag_name"]
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._+-]{0,119}", tag):
        raise ValueError("Unexpected release tag")
    branch = f"codex/uc-online2-release-{int(release['id'])}"
    owner = TARGET.split("/")[0]
    if api(f"{TARGET}/pulls?state=all&head={owner}:{branch}"):
        return None
    revision = api(f"{SOURCE}/commits/{tag}")["sha"]
    files, checksum = package(release)
    original = git("show", f"{sha}:{ROOT}/README.md")
    files["README.md"], table = metadata(original, release, revision, files, checksum)
    head = commit(sha, branch, files, tag)
    run = f"https://github.com/{TARGET}/actions/runs/{os.getenv('GITHUB_RUN_ID', 'local')}"
    body = (f"Updates the bundled DLLs from [{tag}]({release['html_url']}) "
            f"([source](https://github.com/{SOURCE}/tree/{revision})).\n\n"
            f"Verified archive SHA-256 `{checksum}` and both DLL architectures. "
            "No patcher, plugins or debug files are included.\n\n"
            f"{table}\n[Compatibility and regression tests]({run})\n\n"
            "Review the release and test results before merging. Check launch, saves and restoring original files.")
    pr = api(TARGET + "/pulls", {"head": branch, "base": base, "draft": True,
                                "title": "Update UC-ONLINE2 to " + tag, "body": body})
    print("Opened", pr["html_url"])
    return head


def eligible_releases(releases, source):
    since = FIRST_PUBLICATION.get(source, "")
    return sorted((r for r in releases if not r["draft"] and r["published_at"]
                   and r["published_at"] >= since), key=lambda r: r["published_at"])


def main():
    releases = api(SOURCE + "/releases?per_page=100", paginate=True)
    published = eligible_releases(releases, SOURCE)
    print(f"Found {len(published)} eligible releases in {SOURCE}")
    heads = []
    failed = []
    base, sha = fetch_base()
    print("Target branch:", base, sha)
    for release in published:
        try:
            head = propose(release, base, sha)
            if head:
                heads.append(head)
        except Exception as error:
            print(f"::error::Release {release['id']} could not be processed: {error}")
            failed.append(release["id"])
    with Path(os.environ["GITHUB_OUTPUT"]).open("a") as output:
        print("heads=" + json.dumps(heads), file=output)
    if failed:
        raise SystemExit(f"Failed releases: {failed}")


if __name__ == "__main__":
    main()
