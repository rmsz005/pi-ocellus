# Third-party notices

ocellus is licensed under the Apache License 2.0 (see `LICENSE` and `NOTICE`).
It contains no copied third-party source code that we know of, except as noted
below. It links two libraries dynamically on the Pi; it does not ship them.

## 5x7 bitmap font (`src/stamp.cpp`)

The 95 glyphs (printable ASCII) that draw the time stamp on the live video are
a hand-entered table of 5x7 pixel patterns, one byte per row.

**Source: unknown.** The table came in with the first version of the time
stamp (commit 851f466, 2026-10-02), which was written with the help of an AI
assistant. The commit message, the code comments and the project history do
not say where the glyph shapes come from, and nothing in the repository records
a copied font file. Plain 5x7 dot-matrix shapes like these are very common
and nobody can claim them as a creative work, but we have not verified that
they match no particular licensed font. If you recognise the source, or have
a concern, please report it (see `SECURITY.md` for private contact, or open an
issue) and we will replace the table.

## Libraries the binary links (not included in this repository or the release)

| Library | License | Used for |
|---|---|---|
| libcamera | LGPL-2.1-or-later | the camera pipeline; linked dynamically from the Pi's own packages |
| libjpeg / libjpeg-turbo | IJG license, BSD-3-Clause (and zlib for parts) | JPEG encoding of photos; linked dynamically from the Pi's own packages |

Because both are loaded as shared libraries from the operating system, you can
replace them with other builds (LGPL-2.1 section 6). Their source and license
texts are available from the Raspberry Pi OS / Debian packages
(`apt source libcamera`, `apt source libjpeg-turbo`).

The cross-compiler image in `cross/` uses Debian packages and the Raspbian and
Raspberry Pi archives to build the binary; none of their files are part of the
release file `ocellus-linux-armv6`.
