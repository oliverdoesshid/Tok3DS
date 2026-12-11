#!/usr/bin/env python3
"""Regenerate docs/qr-cia.png, the FBI install QR code.

The code points at the newest GitHub release CIA. The address is fixed,
so the picture changes only when the address here changes. Keep this
address in step with README.md and docs/INSTALL.md. `make` runs this
script on every build, so the picture in the repo can never go stale.

Needs the qrcode package:  python -m pip install "qrcode[pil]"
"""
import os
import sys

URL = ("https://github.com/oliverdoesshid/Tok3DS/releases/latest/"
       "download/tiktok3ds.cia")
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                   "..", "docs", "qr-cia.png")


def main():
    try:
        import qrcode
        import PIL.Image  # make_image() needs it for PNG output
    except ImportError:
        print("QR code not updated: install the qrcode package first:")
        print("  python -m pip install \"qrcode[pil]\"")
        return 1
    qr = qrcode.QRCode(
        error_correction=qrcode.constants.ERROR_CORRECT_M,
        border=2, box_size=10)
    qr.add_data(URL)
    qr.make(fit=True)
    img = qr.make_image(fill_color="black", back_color="white")
    img.save(OUT)
    print("wrote " + os.path.normpath(OUT))
    return 0


if __name__ == "__main__":
    sys.exit(main())
