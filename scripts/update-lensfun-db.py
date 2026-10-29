"""Vendor the lensfun lens database (data/db/*.xml) at a pinned commit.

Usage: python scripts/update-lensfun-db.py [commit]   (default: current master)

The XML files land in plugins/lens-correction/data/lensfun/ and are embedded
into the lens-correction plugin as Qt resources. The database is licensed
CC BY-SA 3.0 (attribution is in the plugin manifest and SOURCE.txt); only the
data is used, not the LGPL lensfun library.
"""
import io
import json
import pathlib
import sys
import tarfile
import urllib.request

REPO = "lensfun/lensfun"
DEST = pathlib.Path(__file__).resolve().parent.parent / "plugins" / "lens-correction" / "data" / "lensfun"


def fetch(url):
    request = urllib.request.Request(url, headers={"User-Agent": "JanusPic-update-lensfun-db"})
    with urllib.request.urlopen(request, timeout=120) as response:
        return response.read()


def main():
    commit = sys.argv[1] if len(sys.argv) > 1 else json.loads(
        fetch(f"https://api.github.com/repos/{REPO}/commits/master"))["sha"]
    archive = tarfile.open(fileobj=io.BytesIO(fetch(f"https://codeload.github.com/{REPO}/tar.gz/{commit}")))
    DEST.mkdir(parents=True, exist_ok=True)
    for old in DEST.glob("*.xml"):
        old.unlink()
    count = 0
    for member in archive.getmembers():
        parts = member.name.split("/")
        if member.isfile() and parts[1:3] == ["data", "db"] and parts[-1].endswith(".xml"):
            (DEST / parts[-1]).write_bytes(archive.extractfile(member).read())
            count += 1
    (DEST / "SOURCE.txt").write_text(
        f"lensfun database, https://github.com/{REPO}/tree/{commit}/data/db\n"
        "License: Creative Commons Attribution-ShareAlike 3.0 (CC BY-SA 3.0)\n"
        "Updated with scripts/update-lensfun-db.py; do not edit the XML files by hand.\n",
        encoding="utf-8", newline="\n")
    print(f"{count} files from {commit}")


if __name__ == "__main__":
    main()
