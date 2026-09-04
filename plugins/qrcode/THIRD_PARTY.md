# QR Code third-party components

This plugin vendors two small, dependency-free libraries so recognition and
generation remain fully offline and do not restore JanusPic's retired OpenCV
runtime.

- **quirc**, revision `927d680904dc95fdff4cd9d022eb374b438ff8f2`,
  by Daniel Beer. ISC License; the packaged notice is `LICENSE-quirc.md`.
- **QR Code generator**, revision
  `3c6d0b3cefb4e049dc337e82237c9644399716a8`, by Project Nayuki.
  MIT License; the packaged notice is `LICENSE-qrcodegen.md`.

The source files are intentionally kept unmodified. JanusPic's Qt adapter and
resource limits live under `src/`.
