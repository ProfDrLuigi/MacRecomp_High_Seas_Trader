"""Build the three native wrappers from a local copy of the English disc."""
import argparse
import concurrent.futures
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import zipfile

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

def windows(build, output, png, jobs):
    cc = ["x86_64-w64-mingw32-g++"]
    objects = compile_units(build, "win", cc, jobs)
    exe = build / (NAME + ".exe")
    icon = build / "game.ico"
    run("magick", png, "-define", "icon:auto-resize=256,128,64,48,32,16", icon)
    resource = build / "game.rc"
    resource.write_text(f'1 ICON "{icon.as_posix()}"\n' + """1 VERSIONINFO
FILEVERSION 1,0,0,0
PRODUCTVERSION 1,0,0,0
BEGIN
 BLOCK "StringFileInfo"
 BEGIN
  BLOCK "040904B0"
  BEGIN
   VALUE "FileDescription", "High Seas Trader"
   VALUE "FileVersion", "1.0.0"
   VALUE "ProductName", "High Seas Trader"
   VALUE "ProductVersion", "1.0.0"
  END
 END
 BLOCK "VarFileInfo"
 BEGIN
  VALUE "Translation", 0x409, 1200
 END
END
""")
    run("x86_64-w64-mingw32-windres", resource, build / "resources.o")
    flags = ["-static", "-municode", "-mwindows", "-DUNICODE", "-D_UNICODE",
             "-lwinmm", "-lbcrypt", "-lcomdlg32", "-lshell32", "-lgdi32"]
    link(build, cc, [SRC / "windows.cpp", build / "resources.o"], objects, flags, exe)
    with zipfile.ZipFile(output / f"High-Seas-Trader-Windows-x64-{VERSION}.zip", "w",
                         zipfile.ZIP_DEFLATED, compresslevel=5) as archive:
        archive.write(exe, exe.name)

def android(build, output, png, jobs, sdk, key):
    tool = sdk / "ndk/28.2.13676358/toolchains/llvm/prebuilt/darwin-x86_64/bin"
    tools = sdk / "build-tools/36.0.0"
    jar = sdk / "platforms/android-36/android.jar"
    code = SRC / "android"
    stage = build / "apk"
    stage.mkdir(exist_ok=True)
    for abi, arch in (("arm64-v8a", "aarch64"), ("x86_64", "x86_64")):
        cc = [tool / f"{arch}-linux-android31-clang++", "-fPIC"]
        objects = compile_units(build, abi, cc, jobs)
        library = stage / abi / "libhst.so"
        library.parent.mkdir(exist_ok=True)
        flags = ["-shared", "-static-libstdc++", "-Wl,-z,max-page-size=16384", "-Wl,--no-undefined", "-laaudio"]
        link(build, cc, [code / "jni.cpp"], objects, flags, library)
        run(tool / "llvm-strip", library)
    classes = stage / "classes"
    classes.mkdir(exist_ok=True)
    run("javac", "-encoding", "UTF-8", "-source", "8", "-target", "8", "-classpath", jar,
        "-d", classes, code / "MainActivity.java")
    run(tools / "d8", "--min-api", "31", "--lib", jar, "--output", stage, *classes.rglob("*.class"))
    icon = stage / "res" / "drawable-nodpi" / "ship.png"
    icon.parent.mkdir(parents=True, exist_ok=True)
    run("magick", png, "-resize", "432x432", icon)
    run(tools / "aapt2", "compile", "--dir", stage / "res", "-o", stage / "res.zip")
    run(tools / "aapt2", "link", "-I", jar, "--manifest", code / "AndroidManifest.xml",
        "-o", stage / "base.apk", stage / "res.zip")
    with zipfile.ZipFile(stage / "base.apk", "a") as archive:
        archive.write(stage / "classes.dex", "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
        for abi in ("arm64-v8a", "x86_64"):
            archive.write(stage / abi / "libhst.so", f"lib/{abi}/libhst.so")
    run(tools / "zipalign", "-f", "-P", "16", "4", stage / "base.apk", stage / "aligned.apk")
    password = os.environ.get("HST_KEY_PASSWORD", "android")
    environment = dict(os.environ, HST_KEY_PASSWORD=password)
    if not key.exists():
        key.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["keytool", "-genkeypair", "-keyalg", "RSA", "-keysize", "2048",
                        "-dname", "CN=High Seas Trader Local Build", "-validity", "10000",
                        "-alias", "hst", "-keystore", key, "-storepass:env", "HST_KEY_PASSWORD",
                        "-keypass:env", "HST_KEY_PASSWORD"], env=environment, check=True)
    apk = output / f"High-Seas-Trader-Android-{VERSION}.apk"
    subprocess.run([tools / "apksigner", "sign", "--ks", key, "--ks-key-alias", "hst",
                    "--ks-pass", "env:HST_KEY_PASSWORD", "--v4-signing-enabled", "false",
                    "--out", apk, stage / "aligned.apk"], env=environment, check=True)
    run(tools / "apksigner", "verify", "--verbose", apk)
    run(tools / "zipalign", "-c", "-P", "16", "4", apk)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", required=True, type=Path)
    parser.add_argument("--target", choices=["mac", "windows", "android", "all"], default="all")
    parser.add_argument("--build", type=Path, default=SRC / "build")
    parser.add_argument("--out", type=Path, default=SRC / "build" / "dist")
    parser.add_argument("--sdk", type=Path, default=Path(os.environ.get("ANDROID_HOME", Path.home() / "Library/Android/sdk")))
    parser.add_argument("--key", type=Path, default=Path.home() / ".config/high-seas-trader/local.keystore")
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
    if args.target in ("mac", "all"):
        mac(build, out, png, args.jobs)
    if args.target in ("windows", "all"):
        windows(build, out, png, args.jobs)
    if args.target in ("android", "all"):
        android(build, out, png, args.jobs, args.sdk, args.key)
    print(f"Packages ready in {out}")

if __name__ == "__main__":
    main()
