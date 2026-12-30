# High Seas Trader

Native wrappers for the English DOS edition of **High Seas Trader 1.1** by Impressions Games. Wrapper version **1.0.0**.

| Platform | Target | Graphics and input |
| --- | --- | --- |
| macOS | 26.6+, Apple silicon and Intel | AppKit, Metal 4, mouse and keyboard |
| Windows | Windows 10/11, x64 | Win32, GDI, mouse and keyboard |
| Android | Android 12+, API 31, ARM64 and x86-64 | Landscape, touch, on-screen keyboard and external mouse |

## First launch

Use your own English **HST.ISO**. Select the image at first launch. The wrapper verifies its SHA-256 digest and imports the required files to private application storage. The original disc image can stay wherever you keep it. The game runs locally after import.

- **macOS** — Open High Seas Trader.app. The local build is ad hoc signed.
- **Windows** — Extract the ZIP and open High Seas Trader.exe. It uses standard Windows system libraries.
- **Android** — Install the signed APK and select the image in the Android file picker. A tap acts as a left click. Drag to move the pointer. The keyboard opens for names and save slots.

Press Escape or click during the intro to advance. To save, click the ship in port, choose **Go to Cabin**, open **Game options**, select **Save Game**, then choose a slot and enter a name.

Save slots use the original `GAME0.SAV` through `GAME11.SAV` format. On macOS they are in ~/Library/Application Support/High Seas Trader/saves and on Windows in %LOCALAPPDATA%\High Seas Trader\saves. Android keeps them in the app's private files directory.

## Implementation and status

The build translates the DOS/4GW LE executable into native C++ basic blocks ahead of time. A shared runtime handles DOS files, the VGA palette, the game clock, mouse callbacks, keyboard input and audio. Each frontend displays the original 320 × 200 framebuffer at a 4:3 aspect ratio. The sound driver plays the disc's VOC and RAW samples and synthesizes its XMIDI sequences with a native software instrument.

This is an early port. The tested route covers the intro, new game, port, cabin, options and saving and loading on Android 12. The Mac build has been tested on Apple silicon and the Windows build under CrossOver. Full campaigns, combat and the Intel builds still need gameplay testing. The software instruments can sound different from the DOS sound cards.

The repository contains the wrapper and translator sources. Game files, generated code, packages and signing keys are kept outside version control. The original game and its assets belong to their respective rights holders.

## Building locally

The build runs on macOS with Python 3.11+, iced-x86 1.21.0 and ImageMagick. Install Xcode with the macOS 26.6 SDK for the Mac target and a MinGW-w64 x86-64 toolchain with windres for Windows. Android uses JDK 21, the Android 36 SDK, build-tools 36.0.0 and NDK 28.2.13676358.

```sh
python3 -m pip install iced-x86==1.21.0
python3 dev/build.py --iso /path/to/HST.ISO --target all
```

Use --target mac, --target windows or --target android for a single platform. The default output is `dev/build/dist`. Use --build and --out to keep private inputs and packages in other directories. Android uses ANDROID_HOME or ~/Library/Android/sdk. The local Android key is created under ~/.config/high-seas-trader. Use --key and HST_KEY_PASSWORD for a separate signing key. Keep the same key for app updates.

The supported disc has SHA-256 `3d779c1a72c76b0bd5b0fa7e7e40d666304e6923270995e0e918ef4f37b7c2ea`.
