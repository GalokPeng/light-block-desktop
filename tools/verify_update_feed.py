"""Metadata only. Never follow redirects or probe an installer."""
import json
from pathlib import Path
from time import sleep
from urllib.request import HTTPRedirectHandler, Request, build_opener

from publish_feed import github, REPO

ENDPOINTS = (
    f"https://raw.githubusercontent.com/{REPO}/updates/latest.json",
    "https://lightblock.galok.cn/latest.json",
    "https://light-block-desktop.vercel.app/latest.json",
)


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


def metadata(url):
    if url not in ENDPOINTS:
        raise ValueError("Unexpected endpoint")
    req = Request(url, headers={"Cache-Control": "no-cache", "Accept": "application/json"})
    with build_opener(NoRedirect()).open(req, timeout=8) as response:
        raw = response.read(32769)
        if len(raw) > 32768:
            raise ValueError("Oversized response")
        return json.loads(raw)


def verify(expected, fetch=metadata, api=github, wait=sleep):
    wanted = {key: expected[key] for key in ("version", "name", "size", "sha256", "url")}
    for delay in (0, 15, 45, 65, 90, 120):
        if delay:
            wait(delay)
        current = api("releases/latest")
        if current["tag_name"] != wanted["version"] or current["draft"] or current["prerelease"]:
            raise ValueError("Release changed during verification")
        assets = [a for a in current["assets"] if a["name"] == wanted["name"]]
        if (len(assets) != 1 or assets[0]["state"] != "uploaded" or
                assets[0]["size"] != wanted["size"] or
                assets[0]["digest"] != "sha256:" + wanted["sha256"] or
                assets[0]["browser_download_url"] != wanted["url"]):
            raise ValueError("Release metadata mismatch")
        failures = []
        for url in ENDPOINTS:
            try:
                data = fetch(url)
                if not isinstance(data, dict) or any(data.get(k) != v for k, v in wanted.items()):
                    failures.append(url + " stale or mismatched")
            except (ValueError, OSError) as exc:
                failures.append(url + " " + type(exc).__name__)
        if not failures:
            print("Verified all update feeds for", wanted["version"])
            return
        print("Waiting for public metadata", failures, flush=True)
    raise RuntimeError("Metadata not in sync. Retry verification after correcting the feed.")


if __name__ == "__main__":
    verify(json.loads(Path("release/latest.json").read_bytes()))
