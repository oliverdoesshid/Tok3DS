# FAQ and troubleshooting

## The app

### Is Tok3DS an official TikTok app?

No. It is an unofficial homebrew client. It is not affiliated with
TikTok, ByteDance, tikwm or tikwmapi.

### Does it work on an old 3DS or 2DS?

With the `.3dsx`, the lists, covers and the Saved list work. Video does
not: only the New 3DS, New 3DS XL, New 2DS XL and the New 3DS in a 2DS
body have the MVD hardware decoder. The `.cia` needs a New model; it
cannot start on an old 3DS or 2DS.

### Why does a video have no sound?

Many videos have an AAC track, and Tok3DS plays it with OpenDSP. A video
with no sound track plays silent. TikTok often uses HE-AAC: the app plays
its LC core, so the sound is mono at 22050 Hz and can lack the highest
notes. The player says "the audio did not start" when the DSP service did
not start. Use the `.cia`, and start the app again.

### Sound test checklist (New 3DS)

Use the `.cia` on a New 3DS or New 2DS XL. Do the steps in order and stop
at the first step that fails.

1. Install the `.cia` and start the app. Open the **FOR YOU** list.
2. Tap a video with a music track. It downloads and plays by itself.
3. Listen. The bottom bar shows **SOUND ON** when sound plays, and
   **SOUND OFF - the audio did not start** when it does not.
4. If the sound is hollow or wrong, press **A** to pause it, then **A**
   again to resume it. Press **B** to go back.
5. Play one more video. This checks that the second video still works.

If a step fails, open `sdmc:/3ds/tok3ds/audio.log` on a PC. Send the
last line. It looks like this:

```
be=0 set=0 first=0 rate=0 ch=0 err=0
```

- `be` is the OpenDSP backend. `0` means no decoder opened.
- `set` is `1` when a first decode result is in the line, `0` when no
  decode got that far.
- `first` is the result of the first decode. `0` means it worked.
- `rate` and `ch` are the sample rate and channel count of the first
  decode.
- `err` counts the decodes, timeouts and reads that failed.

### Can I sign in to TikTok?

No. TikTok login needs a web browser and a server that signs each
request. A session cookie would give the app full access to the account,
so Tok3DS never asks for a password or a cookie.

The optional **Service key** is different: it is an API key for a paid
data service, not a TikTok account.

### Why does a video say "Too large"?

A side of the video is over 1024 pixels. That is the limit of the
decoder and the texture. The app refuses the file before it starts the
decoder. Try another video; many TikTok videos are 576 wide and fit.

### Why does the player say "No decoder"?

- You are on an old 3DS or 2DS. The decoder is not there.
- You are using the `.3dsx`. Its permissions may not include the
  decoder. Use the `.cia`.
- A dead MVD session still holds the decoder. Start the app again.

If it still fails on a New model with the CIA, the console cannot play
this file. The app shows the message and returns.

### Why is a list empty or "Service busy"?

The free data service allows about one request a second and has a daily
count for each network address. The app keeps a copy of each list on the
SD card and uses it when the service is busy.

- Wait a minute, then tap **REFRESH**.
- If there is a cached copy, the app shows it.
- A different network gets a different count.
- A paid key gives a larger count.

### Does the app collect data?

No analytics and no accounts. The app sends requests to the data service
(tikwm.com, or api.tikwmapi.com with a key) and downloads covers and
videos from the TikTok CDN. The service sees your network address, as any
web request does.

### Where are the files?

```
sdmc:/3ds/tok3ds/config.txt     settings and the optional key
sdmc:/3ds/tok3ds/cache/         lists, covers and videos
sdmc:/3ds/tok3ds/saved/         downloaded videos and index.txt
```

The certificate bundle is at `sdmc:/config/ssl/cacert.pem`.

### How many videos can I download?

The Saved list holds 48. Remove a video from Saved to make room for a new
one.

### Does CLEAR VIDEOS delete my downloads?

No. CLEAR VIDEOS removes the temporary video files in `cache/`. The
downloads in `saved/` stay until you remove them with REMOVE in the Saved
list.

### How do I remove everything?

Remove the title or the `.3dsx`, then delete `sdmc:/3ds/tok3ds/`. The
certificate file is shared with other apps; keep it unless nothing needs
it.

### Why is the CIA unsigned?

It is homebrew, not a Nintendo-signed title. Luma3DS must have the
signature patch on. FBI refuses an unsigned title when the patch is off.

### Why is there no banner in the Home Menu?

The CIA build uses `bannertool`. If it is not in `PATH`, the CIA is built
with no banner. Install `bannertool` and build again if you want one.

### How do updates work?

Tok3DS checks GitHub for the newest release when it starts, and again
when you tap CHECK FOR UPDATE in Settings. If a newer version exists,
the button reads UPDATE TO x.y.z. Tap it and the app downloads the new
CIA and installs it. The app then closes; open it again for the new
version. If the install step fails, the file stays at
`sdmc:/3ds/tok3ds/update.cia`; install that file with FBI instead.

### Is the key safe?

The key is stored as plain text in `config.txt`. Anyone with the SD card
can read it. The app sends it only to `api.tikwmapi.com`, and it does not
follow redirects for that request. Do not share the card or a backup.
Use a key that you can replace.

## Network

### The first list is slow

The app asks the service for a list and downloads the covers one by one.
The free service is rate limited. Later looks use the cache.

### The app shows a certificate error

Copy `data/cacert.pem` to `sdmc:/config/ssl/cacert.pem`. Check the
spelling and the folders. If Browser 3DS works, the file is probably
already there.

### Can I use another data service?

Yes, if it returns the same JSON as tikwm. Set `api=` in
`config.txt`. The paths are `/feed/list`, `/feed/search` and
`/user/posts`, with the same parameters. The paid host is
`https://api.tikwmapi.com`; its key goes in `x-tikwmapi-key`.

### Does it work offline?

Saved videos and cached lists work. New lists, new covers and new videos
need Wi-Fi.

## Playback

### Why is the video sideways?

The big view turns a portrait video 90 degrees so it can use the wide top
screen. Turn the console sideways. Press **X** or **NORMAL** to see the
caption panel instead.

### How do I make the video bigger?

It opens in the big view. If you see the caption panel, press **X** or
the **BIG** button. A portrait video is turned; turn the console
sideways. Press **X** or **NORMAL** to go back to the caption panel.

### How many frames per second?

The player follows the video timing and drops late frames. The result
depends on the video and the console. The `.cia` has the higher clock and
more memory. There is no frame counter in this release.

### Can I use the Home button during a video?

The app uses the normal application mode. The Home Menu can suspend it.
Close the app from the Home Menu if it does not return.

### The video is sideways or small

The player opens in the big view. It turns a portrait video to fill the
top screen. Turn the console sideways; turn it the other way if the
picture is upside down. Press **X** or **NORMAL** for the smaller view
with the caption. The video keeps its shape; it is not cropped.

### Can I save a video without playing it?

Yes. Choose the row and tap **DOWNLOAD** (or press **Y**). The app
downloads the file and adds it to Saved. Inside the player, the DOWNLOAD
button and **Y** copy the file that is already on the SD card, so they
work without Wi-Fi.

## Legal

TikTok and its content belong to their owners. Use the app for personal
use and follow TikTok's terms and the law in your country. The data
services are unofficial; they can change or stop at any time.
