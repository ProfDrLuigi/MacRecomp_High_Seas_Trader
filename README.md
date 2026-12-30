# High Seas Trader

Native macOS wrapper for the English DOS edition of **High Seas Trader 1.1** by Impressions Games. Wrapper version **1.0.0**.

Requires macOS 26.6 or later on Apple silicon or Intel. The app uses Metal 4, a mouse and a keyboard.

## First launch

You need your own copy of **HST.ISO**. To find information about the required image, search Google for **`HST.ISO my abandonware`**. The app contains no original game data.

Select the image at first launch. The wrapper verifies its SHA-256 digest and imports the required files to private application storage. The original disc image can stay wherever you keep it. The game runs locally after import.

Open **High Seas Trader.app**. The local build is ad hoc signed.

Press Escape or click during the intro to advance. To save, click the ship in port, choose **Go to Cabin**, open **Game options**, select **Save Game**, then choose a slot and enter a name.

Save slots use the original `GAME0.SAV` through `GAME11.SAV` format. You can find them in `~/Library/Application Support/High Seas Trader/saves`.

## Implementation and status

The build translates the DOS/4GW LE executable into native C++ basic blocks ahead of time. A shared runtime handles DOS files, the VGA palette, the game clock, mouse callbacks, keyboard input and audio. The app displays the original 320 × 200 framebuffer at a 4:3 aspect ratio. The sound driver plays the disc's VOC and RAW samples and synthesizes its XMIDI sequences with a native software instrument.

This is an early port. The app has been tested on Apple silicon. A full campaign, combat and Intel Macs still need gameplay testing. The software instruments can sound different from the DOS sound cards.

The repository contains the wrapper and translator sources. Game files, generated code, packages and signing keys are kept outside version control. The original game and its assets belong to their respective rights holders.

## Building locally

The build runs on macOS with Python 3.11+, iced-x86 1.21.0 and ImageMagick. Install Xcode with the macOS 26.6 SDK.

```sh
python3 -m pip install iced-x86==1.21.0
python3 dev/build.py --iso /path/to/HST.ISO
```

The default output is `dev/build/dist`. Use `--build` and `--out` for custom build and output directories.

The supported disc has SHA-256 `3d779c1a72c76b0bd5b0fa7e7e40d666304e6923270995e0e918ef4f37b7c2ea`.
