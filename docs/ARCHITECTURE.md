# Architecture

Tok3DS is a single-process 3DS app: a main thread for input and drawing,
and one worker thread for network and file jobs.

## Threads

**Main thread** (`main.c`)

- Reads the buttons and the touch screen with libctru.
- Runs the screen state machine.
- Draws both screens with citro2d at the display rate.
- Runs the video player (`play.c`), which owns the MVD decoder, the video
  texture and the audio ring while it is open.

**Worker thread** (`job.c`)

- One job at a time: a JSON request or a file download.
- The main thread posts a job and continues to draw.
- The worker reports progress and a result. The main thread reads the
  result in `job_finished()` and changes the screen.
- A cancel flag stops a request. `net.c` checks it in the curl progress
  callback; `job.c` checks it between blocks.

Only the worker makes HTTP requests (curl is initialized at startup).
The UI never blocks on a socket.

## Screens

`gScreen` in `main.c` selects the screen:

```
SC_HOME      menu
SC_LIST      For You, search or creator list
SC_SAVED     saved videos
SC_LOADING   a job is running
SC_SETTINGS  region, after-video, service key, clears
SC_ACCOUNT   service key help and entry
SC_MESSAGE   a message with one button
```

The player is not a screen value. `play_video()` runs a loop until it
returns `PLAY_END`, `PLAY_NEXT`, `PLAY_PREV`, `PLAY_STOP` or an error.
`play_now()` handles that result and can start the next video or repeat
the same file.

## Lists

1. `tt_build_url()` makes the service address for the list kind.
2. The worker gets the answer into a memory buffer (`net.c`).
3. `json.c` parses it into a small value tree with an arena allocator.
4. `tt.c` copies the fields into `TtFeed` (`TtVideo` cards).
5. The answer is kept on the SD card with a time stamp.
6. The list screen draws the cards and asks for covers one at a time.

The app asks for a list at most once per 1.5 seconds. A For You copy under
five minutes old opens from the SD card. A busy answer never replaces a
good cached list.

## Covers

`image.c` loads a JPEG with `stb_image`, scales it to the size the screen
needs, and uploads it as an RGB565 texture. There are four slots: three
row covers and one large preview. Covers are cached in `cache/` as JPEG
files; the textures are made again at each start.

## Video

1. `mp4.c` reads the MP4 sample tables and gives one H.264 sample at a
   time.
2. The length-prefixed NAL units are changed to Annex B with start codes.
3. The buffer is flushed for the GPU, and MVD decodes it.
4. MVD writes RGB565 to linear memory.
5. `play.c` copies the rows into a power-of-two staging buffer when the
   width needs it, then uses a display transfer to tile it into a
   texture. A power-of-two width goes straight to the texture.
6. citro2d draws the texture and, in the normal view, the caption panel.
   The big view uses `C2D_DrawImageAtRotated` for a portrait video, so it
   fills the wide top screen when the console is turned.
7. DOWNLOAD (or **Y**) copies the open MP4 to `saved/` and adds it to the
   Saved list. The copy runs on the main thread.

The decoder and the texture stop at 1024 pixels on a side. MVD input must
be in the 0x30 window on a New 3DS; the app converts the address with
`osConvertOldLINEARMemToNew()`.

## Audio

1. `mp4.c` reads the AAC sample table, the track timescale and the AAC
   config. It gives one AAC sample at a time.
2. `audio.c` puts an ADTS header in front of each sample and gives it to
   OpenDSP's AAC decoder. HE-AAC plays its LC core: mono at half the
   stated rate (22050 Hz for a 44.1 kHz video).
3. The PCM goes into four linear wave buffers for ndsp, each about
   0.19 s at 22050 Hz. The main loop fills them after a picture.
4. A pause stops the ndsp channel. A seek clears the ring and resets the
   decoder. The picture and the sound start together on the first frame.
5. OpenDSP supplies its own DSP firmware, so no `dspfirm.cdc` file is
   needed. `opendspInit()` replaces `ndspInit()`; the library is in
   `libs/opendsp/` with its BSD-2-Clause license.
6. OpenDSP starts once and stays up. At the end of a video, `audio.c`
   closes only the AAC decoder and the wave queue, so the next video
   loads no firmware and allocates no wave buffers again.
   `audio_shutdown()` stops OpenDSP at the app exit.

## SD card

```
/config.txt          api, region, after, optional key
/cache/list_*.txt    data service answers
/cache/*.ts          time stamps for the answers
/cache/c*.jpg        covers
/cache/v*.mp4        downloaded videos
/saved/index.txt     the Saved list
/saved/*.mp4         downloaded videos
```

The app makes the folders at the first start. The cache can be cleared
from Settings; Saved is separate.

## Limits

| Limit | Value |
| --- | --- |
| Video side | 1024 pixels |
| List size | 48 videos |
| JSON answer | 768 KB |
| Video download | 64 MB |
| Cover slots | 4 textures |

The CIA gets 124 MB and 804 MHz. A `.3dsx` runs with the normal
application memory and clock.

## CIA requirements

The video decoder needs more than a normal app:

- `mvd:STD` in the service access list
- the `mvd` module as a dependency
- kernel 2.44 or later
- 124 MB, 804 MHz, the L2 cache, affinity mask 3

Sound needs the DSP:

- `dsp::DSP` in the service access list
- the `dsp` module as a dependency

`resources/cia.rsf` holds them. `main.c` also calls
`osSetSpeedupEnable(true)`. A `.3dsx` cannot set these values, which is
why the CIA is the recommended build for video.
