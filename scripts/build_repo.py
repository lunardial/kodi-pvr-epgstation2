#!/usr/bin/env python3
"""Builds the Kodi add-on repository site published on GitHub Pages.

Usage: build_repo.py <dir with release zips> <repository add-on dir> <output dir>

Layout of the output (one directory per platform, see repository.lunardial/addon.xml):
  <platform>/addons.xml, <platform>/addons.xml.md5
  <platform>/<id>/<id>-<version>.zip
  common/  - the repository add-on itself (platform "all")
  index.html, repository.lunardial.zip - for the first installation
"""
import hashlib
import html
import shutil
import sys
import zipfile
import xml.etree.ElementTree as ET
from pathlib import Path


def platform_of(root):
    node = root.find("./extension[@point='xbmc.addon.metadata']/platform")
    text = (node.text or "").strip() if node is not None else ""
    return "common" if text in ("", "all") else text


def addon_xml_from_zip(path):
    with zipfile.ZipFile(path) as z:
        names = [n for n in z.namelist() if n.count("/") == 1 and n.endswith("/addon.xml")]
        if len(names) != 1:
            raise SystemExit(f"{path}: expected one <id>/addon.xml, found {names}")
        return z.read(names[0]).decode("utf-8")


def strip_declaration(text):
    text = text.strip()
    if text.startswith("<?xml"):
        text = text[text.index("?>") + 2:].strip()
    return text


def zip_directory(src, dest):
    with zipfile.ZipFile(dest, "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted(src.rglob("*")):
            if f.is_file():
                z.write(f, Path(src.name) / f.relative_to(src))


def main():
    zips_dir, repo_addon_dir, out = (Path(a) for a in sys.argv[1:4])
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)

    entries = {}  # platform -> list of addon.xml texts

    def add(platform, addon_id, version, xml_text, zip_src=None, src_dir=None):
        dest = out / platform / addon_id / f"{addon_id}-{version}.zip"
        dest.parent.mkdir(parents=True, exist_ok=True)
        if zip_src:
            shutil.copyfile(zip_src, dest)
        else:
            zip_directory(src_dir, dest)
        entries.setdefault(platform, []).append(strip_declaration(xml_text))
        return dest

    for path in sorted(zips_dir.glob("*.zip")):
        text = addon_xml_from_zip(path)
        root = ET.fromstring(text)
        add(platform_of(root), root.get("id"), root.get("version"), text, zip_src=path)

    repo_xml = (repo_addon_dir / "addon.xml").read_text(encoding="utf-8")
    repo_root = ET.fromstring(repo_xml)
    repo_id, repo_version = repo_root.get("id"), repo_root.get("version")
    repo_zip = add("common", repo_id, repo_version, repo_xml, src_dir=repo_addon_dir)
    shutil.copyfile(repo_zip, out / f"{repo_id}.zip")

    for platform, items in entries.items():
        body = '<?xml version="1.0" encoding="UTF-8"?>\n<addons>\n' + "\n".join(items) + "\n</addons>\n"
        (out / platform / "addons.xml").write_text(body, encoding="utf-8")
        md5 = hashlib.md5(body.encode("utf-8")).hexdigest()
        (out / platform / "addons.xml.md5").write_text(md5, encoding="utf-8")

    link = html.escape(f"{repo_id}.zip")
    (out / "index.html").write_text(f"""<!DOCTYPE html>
<html lang="ja"><head><meta charset="utf-8"><title>lunardial Kodi add-on repository</title></head>
<body>
<h1>lunardial Kodi add-on repository</h1>
<p><a href="{link}">{link}</a> ({repo_version})</p>
<p>Kodi の「zip ファイルからインストール」でこの zip を入れてください。
Install this zip in Kodi with "Install from zip file".</p>
<p><a href="https://github.com/lunardial/kodi-pvr-epgstation2">GitHub</a></p>
</body></html>
""", encoding="utf-8")
    (out / ".nojekyll").write_text("")

    for f in sorted(out.rglob("*")):
        if f.is_file():
            print(f.relative_to(out))


if __name__ == "__main__":
    main()
