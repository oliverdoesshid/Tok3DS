# Tok3DS

<img src="icon.png" width="48" alt="Tok3DS icon">

A TikTok client for the **New 3DS**, **New 3DS XL**, **New 2DS XL** and
**New 3DS in a 2DS body**.

Browse the For You list, search by words, or open one creator's posts.
Covers, captions and counts are on the top screen. The list is on the
touch screen. Videos play with the console's hardware H.264 decoder.

> **Sound is on.** The app decodes the video's AAC track with OpenDSP.
> HE-AAC plays its LC core: mono at 22050 Hz.

## Features

- For You, search and creator lists
- Covers, captions, plays, likes, comments and shares
- Hardware video decoding (MVD) on New models
- Sound from the video's AAC track, with OpenDSP
- Downloads on the SD card, in the Saved list
- Big video view: a portrait video is turned to fill the top screen
- Offline copy of the last list
- Region choice for the trend list
- Next / repeat / back at the end of a video
- Touch and buttons; one tap on a row plays the video
- Optional paid data service key

## Requirements

- A **New** model for video. With the `.3dsx`, the lists open on an old
  3DS, but only a New model has the video decoder, so a video cannot play
  there. The `.cia` needs a New model.
- An SD card and Wi-Fi for the first list.
- No DSP firmware file is needed: OpenDSP and its firmware are in the app.
- The certificate bundle: copy
  [data/cacert.pem](https://github.com/oliverdoesshid/Tok3DS/raw/main/data/cacert.pem)
  to `sdmc:/config/ssl/cacert.pem`. If Browser 3DS is already installed,
  the file is there.

## Install

### Install with FBI (QR code)

<img src="docs/qr-cia.png" width="450" alt="FBI QR code for the newest Tok3DS CIA">

The code points to the newest `.cia` release.

1. Connect the console to the internet.
2. In FBI, choose **Remote Install**, then **Scan QR Code**.
3. Scan the code.
4. Choose **Install and delete CIA** (or **Install**).
5. Copy the certificate bundle to `sdmc:/config/ssl/cacert.pem` before the
   first start. The link is in Requirements.
6. Start **TikTok 3DS** from the Home Menu.

The `.cia` is unsigned. Turn on the Luma3DS signature patch. It needs a
**New** model.

Direct link:
<https://github.com/oliverdoesshid/Tok3DS/releases/latest/download/tiktok3ds.cia>

If the code does not scan, download the `.cia` on a computer and copy it
to the SD card. Then install the file in FBI.

### Install from a file

1. Download the newest release, or build `tiktok3ds.3dsx` and
   `tiktok3ds.cia` with [docs/BUILD.md](docs/BUILD.md). The build files
   are not in the git tree; the release has them.
2. Copy the certificate bundle as shown above.
3. Use one of these:
   - **.3dsx**: copy `tiktok3ds.3dsx` to `sdmc:/3ds/` and open it from
     the Homebrew Launcher.
   - **.cia**: copy `tiktok3ds.cia` to the SD card and install it with
     FBI. The file is unsigned, so Luma3DS must have the signature patch
     on. The CIA gets 124 MB of memory, 804 MHz, the L2 cache and the
     decoder permission. A .3dsx gets none of that.
4. Start the app. It makes its folders at the first start.

Full steps, updates and removal are in [docs/INSTALL.md](docs/INSTALL.md).

## Controls

| Button | Action |
| --- | --- |
| Up / Down | move the choice |
| ZL / ZR | move a page of three |
| A | play the chosen video |
| Y | download the video to Saved (list or player) |
| X | switch the video view (player) |
| B | back, or stop the video |
| START | quit from the home screen |
| Touch | every button; one tap on a row plays it |

In the player: **A** pauses, **B** stops, **R** goes to the next video,
**L** to the previous one, **LEFT / RIGHT** jumps 10 seconds. **Y**
downloads the video to Saved while it plays.

The video opens in a **big view** on the whole top screen. A portrait
video is turned 90 degrees, so turn the console sideways to watch it.
Press **X** or **NORMAL** to see the caption panel; **BIG** goes back to
the large view afterwards. The
**Settings > After video** choice sets what happens when a video ends:
**NEXT** starts the next video, **REPEAT** plays this one again, and
**BACK** returns to the list.

A video with a side over 1024 pixels is refused with a message. That is
the limit of the decoder and the screen texture.

## Settings

Open **SETTINGS** at the bottom left of the home screen.

| Setting | What it does |
| --- | --- |
| REGION | Sets the region of the trend list |
| AFTER VIDEO | NEXT, REPEAT or BACK at the end of a video |
| SERVICE KEY | Adds a paid data service key (not a TikTok login) |
| CLEAR COVERS | Removes the cover pictures from the cache |
| CLEAR VIDEOS | Removes the cached video files; Saved is not touched |
| CLEAR LISTS | Removes the saved list answers; REFRESH asks again |

The values live in `sdmc:/3ds/tok3ds/config.txt`:

```
api=https://tikwm.com/api
region=US
after=next
```

## Data service

The lists come from `https://tikwm.com/api`, a free unofficial service
that reads TikTok. It is rate limited: the app asks for a list at most
about once every 1.5 seconds, keeps each answer on the SD card, and shows
the cached copy when the service is busy.

A For You copy under five minutes old opens without a request. REFRESH
always asks the service. If a request is refused, the app waits for the
service's Retry-After (one minute when it sends none) and tries twice by
itself.

No client can go past a limit tied to your network address. For more
requests, use another network, set `api=` to a compatible service, or
use a paid key.

## Service key (optional)

The free service needs no account. If you have a paid account at
[tikwmapi.com](https://tikwmapi.com/), make an API key and enter it in
**Settings > Service key**. The app then uses
`https://api.tikwmapi.com` and sends the key in the `x-tikwmapi-key`
header, only to that host. It never sends the key to the free service or
to the video servers. Settings shows the requests left for the plan.

A paid plan is needed for more requests; the free BASIC plan may not
include the feed and search calls. The key is stored as plain text in
`config.txt`. Anyone with the card can read it: do not share the card or
a backup. The app says "key saved", not "signed in"; the service tests
the key on the next list.

**TikTok itself cannot be signed in from this app.** TikTok login needs a
web browser and a server that signs the app's requests. A session cookie
gives full account access, so the app never asks for one. Do not type
your TikTok password into a homebrew app.

## Saved and cache

**DOWNLOAD** (or **Y**) downloads the video to `saved/` and adds it to
the Saved list. In the player, the same button copies the file that is
already on the SD card, so it works without Wi-Fi.

Videos in `cache/` are about 12 MB each and stay there after a look.
**CLEAR VIDEOS** removes those cached files. It does not touch Saved.
The Saved list holds up to 48 videos; remove one to make room.

Saved videos and the cached lists work without Wi-Fi. Covers load from
the cache when they are there.

## Build

You need devkitPro with devkitARM, libctru, citro2d and the curl ports:

```
pacman -S 3ds-dev 3ds-curl 3ds-mbedtls
```

Run `bash build.sh` (Linux, macOS, MSYS2) or `build.cmd` (Windows). The
outputs are `tiktok3ds.3dsx` and `tiktok3ds.cia`.

The full tool list, the CIA requirements and the source map are in
[docs/BUILD.md](docs/BUILD.md).

## Docs

- [Install](docs/INSTALL.md)
- [Build](docs/BUILD.md)
- [FAQ and troubleshooting](docs/FAQ.md)
- [Architecture](docs/ARCHITECTURE.md)

## Status

- The .3dsx and the .cia build with no warnings from this source.
- `ctrtool` reads the CIA as title `000400000FF3D600`, with 804 MHz, the
  L2 cache, affinity mask 3, services `mvd:STD` and `dsp::DSP`, and
  kernel 2.44.
- The app starts in the Azahar emulator, makes its SD folders and draws
  the home screen.
- The MP4 audio parser was tested on a PC with a real TikTok video: 134
  AAC samples, valid ADTS frames, and 6.2 seconds of sound from ffmpeg.
- The paid service answers 401 for a missing or wrong key, and its feed,
  search and user paths match the free service paths.

Not checked in this release: playback on real hardware (Azahar has no
working MVD), sound on real hardware, the network from the emulator, and
the touch screen. Try a video on a New 3DS with the .cia first. If the
decoder does not start, start the app once more: a dead MVD session can
hold the decoder for a moment. If the player says the audio did not
start, check the DSP service and start the app again.

## Credits

Built with [devkitPro](https://devkitpro.org/): libctru, citro2d,
citro3d, curl and mbedTLS. The AAC decoder and DSP firmware come from
[OpenDSP](https://github.com/Cellenseres/OpenDSP), BSD-2-Clause; the
license and source note are in `libs/opendsp/`. The certificate bundle
comes from the curl project. `stb_image.h` is public domain. The icon,
banner and code are by the Tok3DS author.

Tok3DS is not affiliated with TikTok, ByteDance, tikwm or tikwmapi.
TikTok is a trademark of its owner.

## License

No license has been chosen yet. Until one is added, the usual copyright
rules apply: ask the author before you reuse the code.
