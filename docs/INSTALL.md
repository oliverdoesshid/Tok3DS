# Install Tok3DS

This guide is for a console that already runs homebrew. It does not
explain how to install custom firmware. See the Luma3DS and Homebrew
Launcher guides for that.

## 1. Check the model

Tok3DS needs a **New** model for video:

- New 3DS
- New 3DS XL
- New 2DS XL
- New 3DS in a 2DS body

With the `.3dsx`, the lists, covers and Saved list open on an old 3DS or
2DS. The video player does not: the hardware decoder (MVD) is only in
the New models. The `.cia` is built for New models and cannot start on an
old model.

The extra memory, the 804 MHz clock and the decoder permission come from
the **.cia** title. A `.3dsx` runs with less memory and the old clock.

## 2. Copy the certificate file

The app uses HTTPS. It needs the curl certificate bundle:

1. Make the folder `sdmc:/config/ssl/` if it is not there.
2. Copy `data/cacert.pem` from this repository to
   `sdmc:/config/ssl/cacert.pem`.

If Browser 3DS is already installed, the file is probably there. Check
the spelling: `cacert.pem`, all lowercase.

Without the file, the app starts but cannot make a secure connection to
the data service.

## 3. Choose .3dsx or .cia

### .3dsx (Homebrew Launcher)

1. Copy `tiktok3ds.3dsx` to `sdmc:/3ds/`.
2. Start the Homebrew Launcher.
3. Open **tiktok3ds**.

The app makes these folders at the first start:

```
sdmc:/3ds/tok3ds/config.txt
sdmc:/3ds/tok3ds/cache/
sdmc:/3ds/tok3ds/saved/
```

`saved/` holds each video you download with **DOWNLOAD** or **Y**. The
Saved list reads `saved/index.txt`.

A `.3dsx` is easy to update: replace the file. It cannot use the New 3DS
speed or the decoder permission of a CIA. If the player says "No
decoder", try the CIA.

### .cia (Home Menu title)

#### Install from GitHub with a QR code

<img src="qr-cia.png" width="450" alt="FBI QR code for the newest Tok3DS CIA">

1. Connect the console to the internet.
2. In **FBI**, choose **Remote Install**, then **Scan QR Code**.
3. Scan the code.
4. Choose **Install and delete CIA** (or **Install**).
5. Copy [cacert.pem](https://github.com/oliverdoesshid/Tok3DS/raw/main/data/cacert.pem)
   to `sdmc:/config/ssl/cacert.pem` before the first start.
6. Start **TikTok 3DS** (the Home Menu name).

The code points to the newest `.cia` release:
<https://github.com/oliverdoesshid/Tok3DS/releases/latest/download/tiktok3ds.cia>.
If the code does not scan, download the `.cia` on a computer and copy it
to the SD card. Then use the steps below.

#### Install a file from the SD card

1. Copy `tiktok3ds.cia` to the SD card.
2. Start **FBI**.
3. Find the file and install it.
4. The file is unsigned. Luma3DS must have the signature patch on.
   Without the patch, FBI refuses the install or the Home Menu refuses to
   start the title.
5. Start **TikTok 3DS** (the Home Menu name) from the Home Menu.

The CIA title ID is `000400000FF3D600`. It asks for:

- 124 MB of memory
- 804 MHz and the L2 cache
- affinity mask 3
- the `mvd:STD` service
- the `mvd` module (title `0004013020004102`)
- kernel release 2.44 or later

`ctrtool` can show these values in the exheader.

## 4. First start

- Allow the app to use Wi-Fi when the console asks.
- Open **FOR YOU** with **A** or a touch.
- The first list can take a few seconds. The free data service allows
  about one request a second.
- Tap a row to play the video at once. The app downloads the file first
  when it is not on the SD card.

If the app shows a certificate or network error, check the file from
step 2 and the Wi-Fi. See [FAQ](FAQ.md).

## 5. Update

- **.3dsx**: replace `sdmc:/3ds/tiktok3ds.3dsx`.
- **.cia**: install the new `.cia` over the old title with FBI.

The settings, the cache and the Saved list stay in
`sdmc:/3ds/tok3ds/` and are not removed by an update.

## 6. Remove

To remove the app and its data:

1. Remove the title in FBI, or delete the `.3dsx` from `sdmc:/3ds/`.
2. Delete `sdmc:/3ds/tok3ds/`.

The certificate file `sdmc:/config/ssl/cacert.pem` is shared with other
apps. Keep it unless no app needs it.

## Common problems

| Message | Likely cause | What to do |
| --- | --- | --- |
| No network | No Wi-Fi, or the certificate file is missing | Connect to Wi-Fi, copy `cacert.pem`, start again |
| No decoder | A `.3dsx`, an old model, or a dead MVD session | Use the CIA on a New model, or start the app again |
| Too large | A side is over 1024 pixels | Use another video |
| Service busy | The free service is rate limited | Wait; the app retries, or use the cached list |
| Invalid signature | Luma3DS signature patch is off | Turn the patch on, install again |
| No banner in the Home Menu | `bannertool` was not found at build time | Build again with `bannertool` in `PATH` |

More answers are in [FAQ](FAQ.md).
