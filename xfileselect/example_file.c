// example_file.c - choose a file
//
//   ./example_file [-f filter] [-s scale] [folder]
//
//   ./example_file                     all files, from the current folder
//   ./example_file -f .mid,.midi ~     only these types (and folders)
//   ./example_file -s 2 /usr           double size
//
// Prints the chosen path; the exit status is 0 if one was chosen, else 1.

// Override visual defaults BEFORE including xfileselect.c
#define FC_DEFAULT_WIDTH        450
#define FC_DEFAULT_HEIGHT       300
// Text font: any xbmfont font; this is the default, which looks like X's "fixed"
#include "fonts/xbf_fixed_6x13.h"
#define FC_FONT                 xbf_fixed_6x13

// Include the implementation exactly once in one translation unit:
#include "xfileselect.c"

int main(int argc, char **argv) {
    const char *filter = NULL;          // NULL = all files
    int opt;

    while ((opt = getopt(argc, argv, "f:s:")) != -1) {
        if (opt == 'f') {
            filter = optarg;
        } else if (opt == 's') {
            // the same font scaled; window and columns follow
            x11_filechooser_font(&xbf_fixed_6x13, atoi(optarg));
        } else {
            fprintf(stderr, "usage: %s [-f .ext,.ext] [-s scale] [folder]\n", argv[0]);
            return 2;
        }
    }

    char *path = x11_filechooser(
        optind < argc ? argv[optind] : NULL,    // start_path (NULL = current folder)
        "Example - Open File",                  // title (WM)
        "Select a file",                        // header_text (shown above the list)
        filter,                                 // filter_ext
        FC_MODE_FILE,                           // mode
        NULL                                    // help_text (NULL = default)
    );

    if (!path) {
        printf("No file chosen.\n");
        return 1;
    }
    printf("Chosen file: %s\n", path);
    free(path);
    return 0;
}
