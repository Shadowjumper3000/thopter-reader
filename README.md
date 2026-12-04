# Thopter Reader

![Thopter Reader flashing one word](docs/screenshot.png)

Speed-read PDFs and EPUBs from your own book server. Thopter Reader browses any OPDS catalog
(Kavita, Komga, Calibre-Web), downloads the book you pick, and flashes it one
word at a time with the fixation letter held at the center in the Omarchy
accent. Colors follow the Omarchy theme live. Press M to drop back to the normal page view at the same spot.

```sh
bin/build && build/thopter-reader           # library
build/thopter-reader book.epub              # straight into the reader
build/thopter-reader --search               # library with the search box focused
bin/test                                    # unit tests, offscreen
bin/install                                 # package it into the app launcher
```

Set the feed URL once in the library (Kavita: User settings > 3rd party
clients > OPDS URL, which has your API key in it). Downloads are cached in
`~/.cache/thopter-reader/thopter-reader/`.

| Key | Action |
|-----|--------|
| Space | Play / pause |
| M | Switch between speed reading and normal reading |
| N | Finish this chapter and open the next |
| ↑ / ↓ | Faster / slower (25 wpm); scroll when reading an EPUB normally |
| ← / → | One word back / forward |
| Shift + ← / → | 50 words back / forward |
| Ctrl+F or / | Search the library |
| L or Esc | Back to the library |
| Enter / Backspace | Open / up one level in the library |
| ? | Help |
| Q | Quit |

Scanned PDFs without a text layer can only be read normally.
