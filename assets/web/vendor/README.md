# Vendored in the setup page

| File | What | Source | Licence |
|---|---|---|---|
| `jsQR.js` | jsQR 1.4.0, a QR code decoder (unmodified `dist/jsQR.js`) | npm `jsqr@1.4.0`, https://registry.npmjs.org/jsqr/-/jsqr-1.4.0.tgz, tarball SHA-1 `8efb8d0a7cc6863cb6d95116b9069123ce9eb2d1` (matches the registry) | Apache-2.0, `jsQR.LICENSE` (compatible with this project's GPL-3.0) |

`tools/embed_page.py` gzips it into `lib/hows/src/qr_decoder.h`. The panel serves it at `/qr.js`, and the page loads it only when someone
chooses "Scan the QR code from a photo".
