<img width="456" height="325" alt="xfileselect" src="https://github.com/user-attachments/assets/e6c8d079-fdbf-4db8-932e-6bd0a51279d7" />


# xfileselect

A tiny, single-file X11 file/directory chooser for C programs.

- Standalone or embeddable via `#include "xfileselect.c"`
- File or directory selection mode
- Comma-separated extension filters (e.g. `.mid,.midi,.cmf`)
- Configurable appearance via `#define`s (sizes, font, colors, header/footer text)
- Text drawn with a font built into the program ([xbmfont](https://github.com/realgraybox/xbmfont), bundled): the same look on every X server, UTF-8 file names, long names shortened with "…"
- Grows for large screens: `x11_filechooser_font()` sets a bigger font, and the window, paddings and columns follow
- Minimal dependencies: X11 only

## Example usage

```c
// Optional: override visual defaults before including the implementation
#define FC_DEFAULT_WIDTH   400
#define FC_DEFAULT_HEIGHT  500

// Include the implementation (it pulls in xfileselect.h itself)
#include "xfileselect.c"

#include <stdio.h>
#include <stdlib.h>

int main(void) {
    char *path = x11_filechooser(
        "/home/user",                 // start_path (NULL => current dir)
        "Open File",                  // window title
        "Select a MIDI file",         // header text (shown above file list)
        ".mid,.midi,.cmf",            // extension filter (NULL or "" => all)
        FC_MODE_FILE,                 // FC_MODE_FILE or FC_MODE_DIR
        "[Esc]: Cancel [Enter]: Open"    // status/help line
    );

    if (path) {
        printf("Chosen: %s\n", path);
        free(path);
    } else {
        printf("No file chosen.\n");
    }

    return 0;
}
```

Build (the bundled `xbmfont/` must be on the include path):

```bash
gcc -I./xbmfont myprogram.c -o myprogram -lX11
```

## Trying it out

`make` builds two example programs, one per mode. Both print the chosen path
(exit status 0) or say that nothing was chosen (exit status 1), and start in
the given folder or else the current one:

```bash
./example_file                    # choose a file
./example_file -f .mid,.midi ~    # only these types (and folders)
./example_dir /usr                # choose a folder
./example_dir -s 2 /usr           # at double size
```

They are rebuilt by `make` when `xfileselect.c` changes, so they are handy for
testing changes. Some folders worth a look: `/`, `/dev`, one without read
permission, one with a broken symlink, and one that is deleted while it is
shown (`..` should lead to the nearest parent still there).

## Features

- **Modes**
  - `FC_MODE_FILE`: navigate directories, select a file.
  - `FC_MODE_DIR`: navigate directories, select a directory. Only directories are
    listed; `[Choose this folder]` at the top selects the one shown.
- **Keys and mouse**

  | Action | Input |
  |---|---|
  | Move | Up/Down, Page Up/Down, Home/End, mouse wheel |
  | Select | click |
  | Open a folder or choose a file | Enter, or double click (`FC_DOUBLE_CLICK_MS`, default 400) |
  | Up one folder (the one left is selected) | Backspace, or open `..` |
  | Jump to a name | type its first letters (`FC_TYPE_MS`, default 1000 between letters); the same letter again finds the next |
  | Show or hide names starting with `.` | Ctrl+H (hidden at first) |
  | Cancel | Esc |

- **Listing**: the current path is shown above the list, directories come before
  files, and what is left out is counted at the right ("12 files not shown,
  3 hidden").
- **Large directories**: no limit on the number of entries; file sizes are read
  only for the rows on screen. A resize is redrawn once the size has settled
  (`FC_RESIZE_SETTLE_MS`, default 80).
- **Errors** (a folder that can't be read or opened, a file that is gone) are
  shown in the status line until the next key or click. If the start folder
  can't be used, the dialog opens in the current folder, `$HOME` or `/`.
- **Filtering**
  - Comma-separated extensions, e.g. `".mid,.midi,.cmf"`.
  - Directories are always shown.
- **Visual customization**
  - Define before `#include "xfileselect.c"`:
    - `FC_DEFAULT_WIDTH`, `FC_DEFAULT_HEIGHT`
    - `FC_FONT`, `FC_FONT_SCALE`: the text font, an [xbmfont](https://github.com/realgraybox/xbmfont) font (default `xbf_fixed_6x13` at scale 1, which looks like X's own "fixed" font). Other sizes are in the xbmfont repository's `fonts/`; include the header first, e.g. `#include "fonts/xbf_fixed_10x20.h"` and `#define FC_FONT xbf_fixed_10x20`.
    - Sizes (`FC_DEFAULT_WIDTH`, paddings, `FC_FILE_TEXT_X`, `FC_INFO_TEXT_X` ...) are given for a 13 px font; with a bigger font they grow in step.
    - Color strings: `FC_HEADER_BG_COLOR`, `FC_LIST_BG_COLOR`, etc. (hex like `"0x222222"` or `"#222222"`)
    - Text: `FC_DEFAULT_HELP_TEXT`
  - Header text and window title are set per call.
- **Size at run time**
  - `x11_filechooser_font(font, scale)` sets the font for the dialogs opened after it (`NULL` = `FC_FONT`), e.g. to match the program's own text on a large screen.
- **Text**
  - File names may be UTF-8; bytes that are not valid UTF-8 are shown as Windows-1252/Latin-1, so old 8-bit names still show right.
  - A name too long for its column is shortened in the middle, so its extension stays visible; header and help line end in "…" if the window is too narrow.

## Files

- `xfileselect.h` – public API (`FCMode`, `x11_filechooser()`, `x11_filechooser_font()`).
- `xfileselect.c` – implementation (include once per project).
- `example_file.c` – example: choose a file.
- `example_dir.c` – example: choose a folder.
- `xbmfont/` – the bundled font library (`xbmfont.h`, the 6x13 font, its licence).

## Building your own program

Either:

- Include the implementation directly in one `.c` file:

  ```c
  #define FC_DEFAULT_WIDTH 400
  #include "xfileselect.c"
  ```

  xfileselect.c also compiles the xbmfont implementation. If your program
  compiles it elsewhere (because it draws its own text with xbmfont too),
  `#define FC_NO_XBMFONT_IMPLEMENTATION` before the include - or include
  xfileselect.c after your own `#define XBMFONT_IMPLEMENTATION`, as midiero
  does.

- Or compile separately:

  ```bash
  gcc -I./xbmfont -c xfileselect.c -o xfileselect.o
  gcc -I./xbmfont -o myapp myapp.c xfileselect.o -lX11
  ```

  In this case, put any `#define` visual overrides in a config header included by `xfileselect.c`.

## License

See the license text at the top of `xfileselect.c` and `xfileselect.h`.
The bundled xbmfont is zlib licensed (`xbmfont/LICENSE`); its fonts are public
domain.

