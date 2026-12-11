# Build Tok3DS

## Tools

Install **devkitPro** with the 3DS development packages:

```
pacman -S 3ds-dev 3ds-curl 3ds-mbedtls
```

This gives devkitARM, libctru, citro2d, citro3d, curl, mbedTLS, zlib,
`3dsxtool`, `smdhtool` and `makerom`.

The Makefile uses `bannertool` when it is in `PATH` to put the banner in
the CIA. Without it, the CIA is built with no banner. The icon is
`icon.png`.

Every build also remakes `docs/qr-cia.png`, the FBI install QR code. It
needs Python and the `qrcode` package:

```
python -m pip install "qrcode[pil]"
```

Set `DEVKITPRO` and `DEVKITARM` if your install is not in
`/opt/devkitpro`:

```
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=$DEVKITPRO/devkitARM
```

## Build

From this folder:

```
bash build.sh
```

On Windows, run `build.cmd`, or use an MSYS2 shell with the devkitPro
environment.

The outputs are:

- `tiktok3ds.3dsx` for the Homebrew Launcher
- `tiktok3ds.cia` for the Home Menu (unsigned)

`build.sh` removes the ELF, the map and the SMDH after the build, so only
the two files a user needs stay in the folder.

With `make` directly:

```
make          # .3dsx, .cia and the FBI QR code
make cia      # .cia only
make qr       # FBI QR code only
make clean    # remove the build folder and the outputs
```

If `makerom` is missing, `make` skips the CIA and says so. An old `.cia`
in the folder is removed by `build.sh` so it cannot pass for a new build.

## The CIA

`resources/cia.rsf` sets the values the video decoder and the sound need:

- service `mvd:STD` in the access list
- module `mvd` (`0004013020004102`) in the dependency list
- kernel release 2.44 or later
- 124 MB, 804 MHz, the L2 cache and affinity mask 3
- service `dsp::DSP` and module `dsp` (`0004013000001a02`) for sound

The title ID is `000400000FF3D600`; the product code and the rest are in
the same file.

The CIA has no signature. Luma3DS must have its signature patch on. The
app is for homebrew consoles; do not install it on a console you cannot
recover.

## Test the build

`ctrtool` shows the title and the exheader values:

```
ctrtool tiktok3ds.cia
```

Check the title ID, the memory size, the clock, the service list and the
kernel version.

The app also starts in **Azahar**. The home screen and the other screens
can be tried there, but the network, the touch screen, the video and the
sound were not tested in the emulator. The video decoder cannot work:
Azahar has no working MVD, so `play.c` returns "No decoder". Use real
hardware for playback and sound tests.

## Source map

| File | Part |
| --- | --- |
| `source/main.c` | Screens, input, settings, lists, covers and playback control |
| `source/play.c` | MVD video player and its UI |
| `source/audio.c` | AAC sound: OpenDSP decoder and the ndsp wave ring |
| `source/mp4.c` | MP4 demuxer: sample tables, H.264 NAL units and AAC samples |
| `source/job.c` | Worker thread for network and file jobs |
| `source/net.c` | curl, HTTPS, headers, cancel and rate-limit values |
| `source/tt.c` | Data service paths and JSON to `TtVideo` |
| `source/json.c` | Small JSON parser with an arena |
| `source/image.c` | JPEG load, scale and texture upload |
| `source/stb_image.h` | Public-domain JPEG/PNG decoder |
| `source/app.h` | Shared types, paths and limits |
| `resources/cia.rsf` | CIA permissions and memory |
| `libs/opendsp/` | AAC decoder, DSP firmware, headers and BSD-2-Clause license |
| `data/cacert.pem` | CA bundle for HTTPS |

`app.h`, `tt.c` and `json.c` do not use 3DS headers for the list logic,
so the JSON and list code can be compiled on a PC for a test. The other
files use libctru or citro2d.

## Hardware notes

- MVD reads its input from the **0x30** memory window on a New 3DS.
  `libctru` converts the physical address only, so `play.c` also calls
  `osConvertOldLINEARMemToNew()`.
- The decoder and the texture stop at 1024 pixels on a side. Larger
  videos are refused with a message before the decoder starts.
- The decoder output is RGB565. The texture needs a power-of-two width,
  so most videos get one row copy per frame. A width that is already a
  power of two goes to the texture with one display transfer.
- The player targets the video's own timing and drops late frames. It
  plays AAC sound through OpenDSP and ndsp. HE-AAC plays its LC core:
  mono at half the stated rate. The vendored library and its firmware
  need no `dspfirm.cdc` file.

## Test the data service

The free service is rate limited. Do not put a loop of requests in a test.
One list request at a time is enough:

```
curl -s "https://tikwm.com/api/feed/list?region=US&count=2"
```

The paid service uses `https://api.tikwmapi.com` and the
`x-tikwmapi-key` header. A missing or wrong key answers `401`.
