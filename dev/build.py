"""Build the native macOS app from a local High Seas Trader disc."""
import argparse
import concurrent.futures
import os
from pathlib import Path
import plistlib
import subprocess

from media import prepare
from lift import generate

SRC = Path(__file__).resolve().parent
NAME = "High Seas Trader"
VERSION = "1.0.0"
BUNDLE = "com.profdrluigi.highseastrader"

def run(*args):
    subprocess.run(list(map(str, args)), check=True)

def icon(build):
    png = build / "icon.png"
    run("magick", "-size", "1024x1024", "xc:none", "-draw", "@" + str(SRC / "icon.mvg"), png)
    return png

def compile_units(build, target, cc, jobs):
    folder = build / target
    folder.mkdir(exist_ok=True)
    files = sorted((build / "gen").glob("*.cpp"))
    objects = [folder / (f.stem + ".o") for f in files]
    def compile_one(pair):
        source, obj = pair
        if obj.exists() and obj.stat().st_mtime >= max(source.stat().st_mtime, (SRC / "cpu.h").stat().st_mtime):
            return
        run(*cc, "-std=c++17", "-O0", "-g0", "-I", SRC, "-c", source, "-o", obj)
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        list(pool.map(compile_one, zip(files, objects)))
    return objects

def link(build, cc, sources, objects, flags, output):
    run(*cc, "-std=c++17", "-O2", "-I", SRC, "-I", build / "gen",
        *(SRC / file for file in ("dos.cpp", "sound.cpp", "media.cpp", "audio.cpp")),
        *sources, *objects, *flags, "-o", output)

def mac(build, output, png, jobs):
    cc = ["clang++", "-arch", "arm64", "-arch", "x86_64", "-mmacosx-version-min=26.6"]
    objects = compile_units(build, "mac-fat", cc, jobs)
    app = output / (NAME + ".app")
    executable = app / "Contents" / "MacOS" / NAME
    executable.parent.mkdir(parents=True, exist_ok=True)
    resources = app / "Contents" / "Resources"
    resources.mkdir(exist_ok=True)
    iconset = build / "AppIcon.iconset"
    iconset.mkdir(exist_ok=True)
    for size in (16, 32, 128, 256, 512):
        for scale in (1, 2):
            suffix = "@2x" if scale == 2 else ""
            run("magick", png, "-resize", str(size * scale), iconset / f"icon_{size}x{size}{suffix}.png")
    run("iconutil", "-c", "icns", iconset, "-o", resources / "AppIcon.icns")
    info = dict(CFBundleName=NAME, CFBundleDisplayName=NAME, CFBundleExecutable=NAME,
                CFBundleIdentifier=BUNDLE, CFBundleShortVersionString=VERSION,
                CFBundleVersion="1", CFBundlePackageType="APPL", CFBundleIconFile="AppIcon",
                LSMinimumSystemVersion="26.6", NSHighResolutionCapable=True, NSPrincipalClass="NSApplication")
    (app / "Contents" / "Info.plist").write_bytes(plistlib.dumps(info))
    frameworks = ["-framework", "AppKit", "-framework", "AudioToolbox", "-framework", "Metal", "-framework", "QuartzCore"]
    link(build, cc + ["-fobjc-arc"], [SRC / "mac.mm"], objects, frameworks, executable)
    run("codesign", "--force", "--sign", "-", app)
    run("codesign", "--verify", "--strict", app)
    run("lipo", "-info", executable)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", required=True, type=Path)
    parser.add_argument("--target", choices=["mac"], default="mac")
    parser.add_argument("--build", type=Path, default=SRC / "build")
    parser.add_argument("--out", type=Path, default=SRC / "build" / "dist")
    parser.add_argument("--jobs", type=int, default=min(8, os.cpu_count() or 1))
    args = parser.parse_args()
    build = args.build.resolve()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    folder = build / "gen"
    folder.mkdir(parents=True, exist_ok=True)
    prepare(args.iso, folder)
    generate((folder / "HST.EXE").read_bytes(), folder)
    png = icon(build)
    mac(build, out, png, args.jobs)
    print(f"App ready in {out}")

if __name__ == "__main__":
    main()
