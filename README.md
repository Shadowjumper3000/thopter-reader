# Thopter Reader

![Thopter Reader demo](docs/media/demo.gif)

(Record it with `bin/record-demo`.)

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

## Screens

- **First run.** With no library yet, the library screen shows only the feed URL field. Paste the OPDS URL and press Load or Enter. Later: the ⋮ menu has *Reload library* and *Change library URL…*.
- **Library.** A grid of covers and folders. Arrow keys move, Enter or a click opens, and the search box (Ctrl+F or /) searches the catalog. *Back* or Backspace goes up one level. The circle on a card marks a book finished. Shift+Up is not bound.
- **Opening a book.** Picking a book downloads it into the cache (a spinner shows meanwhile), then opens it in the speed reader; PDFs without a text layer open in the normal view.
- **Speed reader.** One word at a time with the fixation letter in the accent color. Space plays or pauses, ↑/↓ change wpm, ←/→ step, Shift+←/→ jump 50, and the slider scrubs. The bar shows wpm and the page.
- **Normal view (M).** M toggles to the real page (PDF pages, EPUB text, ↑/↓ scroll) at the same spot, and back.
- **Chapter jump (N).** In multi-chapter books, N or the *Next chapter* button finishes this chapter and opens the next.
- **Voice panel.** The *Voice* button in the reader bar: *Read aloud* switch, voice choice, install or download buttons and status.
- **Help (?).** Overlay listing the keys; ? or Esc closes it.

## Read aloud

Optional, fully local text-to-speech. Open **Voice** in the reader bar, switch
on *Read aloud*, pick a voice, and press Space: sentences are spoken at roughly
the reading speed (the voice caps near 2.5x natural pace) and the flashed word
follows the voice, holding at the end of a sentence until it is spoken. Jumping
with the arrow keys or the slider restarts speech at the new spot.

Voices are [Piper](https://github.com/rhasspy/piper) models (four on offer).
Nothing is bundled. The *Download* button, on your click only, installs what is
missing: the Piper runtime (x86_64 Linux, from the Piper GitHub release) into
`~/.cache/thopter-reader/thopter-reader/piper-runtime/`, then the voice into
`~/.cache/thopter-reader/thopter-reader/voices/`. No package install is needed,
only `aplay` (Arch: `alsa-utils`). On other architectures install `piper`
yourself (Arch: `piper-tts`); a `piper` on PATH is used when no runtime is
installed. At launch the app detects existing runtime and `*.onnx` voices
(including ones you put in the voices folder) and never downloads them again;
the button then reads *installed*. Without Piper or a voice it falls back to
`spd-say` (speech-dispatcher). If neither runs, speech switches itself off and
says why. Voice and on/off persist.

Scanned PDFs without a text layer can only be read normally.
