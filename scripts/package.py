#!/usr/bin/env python3
"""Create a self-contained local APK + source bundle."""
from hashlib import sha256
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

root = Path(__file__).resolve().parents[1]
release = root / "release"
release.mkdir(exist_ok=True)
apk = root / "app/build/outputs/apk/release/app-release.apk"
if not apk.is_file():
    raise SystemExit("build the signed release APK first (./gradlew assembleRelease)")
name = "arrows-root-m08-v0.5.11-release.apk"
target_apk = release / name
target_apk.write_bytes(apk.read_bytes())
files = [
    root / "README.md", root / "README.en.md", root / "LICENSE", root / "settings.gradle", root / "build.gradle",
    root / "gradle.properties", root / "gradlew", root / "gradlew.bat",
    root / ".gitignore", root / ".gitattributes",
    root / "app/build.gradle", root / "app/proguard-rules.pro",
]
for folder in (".github", "app/src", "docs", "native", "scripts", "gradle/wrapper", "third_party"):
    files += [p for p in (root / folder).rglob("*")
              if p.is_file() and ".git" not in p.relative_to(root).parts
              and p.name != ".DS_Store"]
entries = {str(p.relative_to(root)): p.read_bytes() for p in files}
entries[name] = target_apk.read_bytes()
manifest = "".join(f"{sha256(data).hexdigest()}  {path}\n"
                   for path, data in sorted(entries.items()))
entries["SHA256SUMS.txt"] = manifest.encode()
bundle = release / "arrows-root-m08-v0.5.11-bundle.zip"
with ZipFile(bundle, "w", ZIP_DEFLATED, compresslevel=6) as archive:
    for path, data in sorted(entries.items()):
        archive.writestr("arrows-root-m08/" + path, data)
checksums = release / "SHA256SUMS.txt"
checksums.write_text(
    f"{sha256(target_apk.read_bytes()).hexdigest()}  {target_apk.name}\n"
    f"{sha256(bundle.read_bytes()).hexdigest()}  {bundle.name}\n"
)
print(f"APK: {target_apk} {sha256(target_apk.read_bytes()).hexdigest()}")
print(f"ZIP: {bundle} {sha256(bundle.read_bytes()).hexdigest()}")
