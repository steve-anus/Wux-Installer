# Wux Installer

A homebrew app for the Wii U that installs a game straight from a `.wux` disc
image on your SD card. It also installs `.app` (WUP) files you put on the
card. Titles are written to NAND or to a USB drive.

It is based on [Fangal-Airbag](https://github.com/Fangal-airbag)'s .wuhb port
of [Wup Installer GX2](https://github.com/Fangal-Airbag/wup-installer-gx2) and
was created with the help of [Maschell](https://github.com/Maschell)'s
[JNUSLib](https://github.com/Maschell/JNUSLib).

- [Preparing the SD card](#preparing-the-sd-card)
- [Installing](#installing)
- [Building from source](#building-from-source)
- [Tests](#tests)
- [Credits](#credits)
- [AI disclosure](#ai-disclosure)

## Preparing the SD card

```
SD card
├── wudump/
│   ├── yourgame.wux
│   ├── game.key
│   └── common.key
└── install/
    └── SomeName/        WUP files you already have
```

### For a `.wux` install

Create a folder named `wudump` in the root of the SD card and put these three
files in it:

| File | What it is |
| --- | --- |
| `yourgame.wux` | The game dump. If there are several, the alphabetically first is used, so keep one game at a time in the folder. |
| `game.key` | The disc key for that game: 16 bytes raw, or 32 hex characters. |
| `common.key` | Your console's common key: 16 bytes raw, or 32 hex characters. |

`wudump` is the only place the app looks for these files.

### For a WUP install

The app uses a folder named `install` in the root of the card for WUP files.
If you already have WUP files, put each title in its own subfolder there,
for example `/install/SomeName/`.

## Installing

1. Choose **install wux** or **install wup** and press <kbd>A</kbd>.
2. Wait.
3. Choose where to install: NAND or USB.
4. Choose whether to delete the files after installation.
5. Wait some more.
6. Done.

## Building from source

You need Linux with devkitPro installed. Besides devkitPPC and wut, the build
uses these devkitPro packages:

```
ppc-zlib ppc-libpng ppc-libjpeg-turbo ppc-libgd ppc-freetype ppc-glm
ppc-brotli ppc-bzip2 ppc-libmad ppc-libogg ppc-libvorbisidec
```

Then build:

```sh
export DEVKITPRO=/opt/devkitpro   # wherever your devkitPro install is
make
```

The result is `wux_installer.wuhb`, with `.rpx` and `.elf` files built next to
it. `make clean` removes the build output.

## Tests

The code that reads and decrypts `.wux` images, the whole extraction
pipeline (run on small generated disc images with throwaway test keys),
its file cleanup, and the GUI text layout have host tests that run on a PC
under AddressSanitizer and UndefinedBehaviorSanitizer:

```sh
make -C tests/host
```

The GUI test builds against the stand-in headers in `tests/host/gui_stubs`
and needs devkitPro installed (for glm).

The app's suspend and exit handling has its own host harness, which compiles
the real `Application.cpp` and `WuxFlow.cpp` against fakes (see
[its README](tests/host/lifecycle/README.md)):

```sh
make -C tests/host/lifecycle
```

Before publishing a build, run `make leakcheck`. It searches the `.wuhb`, and
the code inside it, for your home folder path and your account name, and
fails if it finds either.

## Credits

A big thanks goes out to:

- [brienj](https://github.com/xhp-creations) for creating the original rpx
  port of WUP Installer GX2
- [Gary](https://github.com/GaryOderNichts) for making the Wii U controller
  mod version
- [Yardape8000](https://github.com/Yardape8000) for creating
  [wup installer y mod](https://github.com/Yardape8000/wupinstaller), which
  WUP Installer GX2 was based on
- [dimok](https://github.com/dimok789), who created the original apps HBL and
  Loadiine, which use the same base, as well as the original wupinstaller
- [Maschell](https://github.com/Maschell) for creating the Aroma environment
  and JNUSLib
- [Fangal-airbag](https://github.com/Fangal-airbag) for the .wuhb port

AES decryption uses [tiny-AES-c](https://github.com/kokke/tiny-AES-c) by
kokke, released into the public domain (`src/wux/third_party/tiny-aes`).

## AI disclosure

The code this fork adds to WUP Installer GX2 was written by AI coding
assistants. The maintainer made key design decisions and tested the
builds on real hardware, but did not write the code. The original WUP
Installer GX2 code and the third-party libraries are the work of the
people credited above.
