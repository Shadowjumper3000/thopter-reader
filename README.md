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
| Space | Play / pause (and speech) |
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

## Read aloud

Optional, fully local text-to-speech. Open **Voice** in the reader bar, switch
on *Read aloud*, pick a voice, and press Space: sentences are spoken at roughly
the reading speed (the voice caps near 2.5x natural pace) and the flashed word
follows the voice, holding at the end of a sentence until it is spoken. Jumping
with the arrow keys or the slider restarts speech at the new spot.

Voices are [Piper](https://github.com/rhasspy/piper) models (four on offer).
None are bundled: *Download* fetches one once, on your click, into
`~/.cache/thopter-reader/thopter-reader/voices/`; after that nothing touches the network. Needs
`piper` and `aplay` (Arch: `piper-tts`, `alsa-utils`). Without them, or before a
voice is downloaded, thopter-reader falls back to `spd-say` (speech-dispatcher). If
neither runs, speech switches itself off and says why. Voice and on/off persist.

Scanned PDFs without a text layer can only be read normally.
