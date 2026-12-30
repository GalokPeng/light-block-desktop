"""Advance updates/latest.json only after publication of the verified GitHub Release."""
import base64
import json
import os
from pathlib import Path
import subprocess

import release


REPO = "GalokPeng/light-block-desktop"
BRANCH = "updates"


def github(path, payload=None):
    command = ["gh", "api", f"repos/{REPO}/{path}"]
    if payload is not None:
        command.extend(["--method", "PUT", "--input", "-"])
    body = None if payload is None else json.dumps(payload).encode("ascii")
    return json.loads(subprocess.run(command, input=body, stdout=subprocess.PIPE,
                                     check=True, timeout=45).stdout)


def publish(version, output, api=github):
    expected = release.update_manifest(version, output)
    if (output / "latest.json").read_bytes() != expected:
        raise ValueError("Build manifest does not match Setup")
    data = json.loads(expected)
    tag = data["version"]
    latest = api("releases/latest")
    if latest["tag_name"] != tag or latest["draft"] or latest["prerelease"]:
        raise ValueError("Cannot publish an unreleased or superseded version")
    assets = [a for a in latest["assets"] if a["name"] == data["name"]]
    if (len(assets) != 1 or assets[0]["state"] != "uploaded" or
            assets[0]["browser_download_url"] != data["url"] or
            assets[0]["size"] != data["size"] or assets[0]["digest"] != "sha256:" + data["sha256"]):
        raise ValueError("Public installer metadata differs from the verified build")

    # The branch is independent of main. The blob SHA protects concurrent edits.
    path = "contents/latest.json"
    old = api(f"{path}?ref={BRANCH}")
    previous = base64.b64decode(old["content"])
    if previous == expected:
        return
    prior = json.loads(previous)["version"]
    if not prior.startswith("v") or release.components(prior[1:]) >= release.components(version):
        raise ValueError("Refusing to overwrite the same or a newer version")
    result = api(path, dict(branch=BRANCH, sha=old["sha"], message=f"Publish {tag} update manifest",
                            content=base64.b64encode(expected).decode("ascii")))
    saved = api(f"{path}?ref={result['commit']['sha']}")
    if base64.b64decode(saved["content"]) != expected:
        raise ValueError("Published update manifest differs from the verified build")


if __name__ == "__main__":
    if os.environ.get("GITHUB_REPOSITORY") != REPO:
        raise SystemExit("Unexpected release repository")
    publish(release.read_version(), Path("release"))
    print("Verified updates/latest.json against public Setup metadata.")
