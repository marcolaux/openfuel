#!/usr/bin/env python3
"""A window screenshot of Vita3K in the colours the game drew.

to_srgb.py IN OUT   (needs Pillow)

screencapture stores the colours of the Mac's display and tags the file with its ICC profile. Vita3K's window is colour
managed, so pure red arrives as 234, 51, 36 on a wide display. This converts back to sRGB with the file's own profile and
drops the profile. A file without one is copied unchanged. The retail frames of the PC game need no conversion: the wine
window is shown as it is, so they hold the game's values even where they carry the display's profile.
"""
import io
import sys

from PIL import Image, ImageCms


def to_srgb(im):
    """The picture as sRGB values, without a profile."""
    profile = im.info.get("icc_profile")
    im = im.convert("RGB")
    if profile:
        im = ImageCms.profileToProfile(im, ImageCms.ImageCmsProfile(io.BytesIO(profile)), ImageCms.createProfile("sRGB"))
        im.info.pop("icc_profile", None)
    return im


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    to_srgb(Image.open(sys.argv[1])).save(sys.argv[2])
