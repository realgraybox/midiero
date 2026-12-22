/*
 * Copyright (C) 2026 M. Glargaard, aka graybox
 *
 * This software is provided "as-is", without any express or implied
 * warranty. In no event will the authors be held liable for any damages
 * arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any purpose,
 * including commercial applications, and to alter it and redistribute it
 * freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you must not
 *    claim that you wrote the original software. If you use this software
 *    in a product, an acknowledgment in the product documentation would
 *    be appreciated but is not required.
 *
 * 2. Altered source versions must be plainly marked as such, and must not
 *    be misrepresented as being the original software.
 *
 * 3. This notice may not be removed or altered from any source distribution.
 */
// xfileselect.c

// 64-bit file sizes and inode numbers in 32-bit builds too, where the C
// library supports it. Only takes effect if no system header came before
// (a program that includes this file should define it itself, first).
// Folders are read without the C library anyway: see "Reading folders".
#if !defined(_FILE_OFFSET_BITS) && !defined(_FEATURES_H)
#define _FILE_OFFSET_BITS 64
#endif

#include "xfileselect.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/time.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

// Text is drawn with xbmfont (embedded bitmap fonts, xbmfont/), so it looks
// the same on every X server and file names can be UTF-8. This file provides
// the xbmfont implementation unless FC_NO_XBMFONT_IMPLEMENTATION is defined
// (for a program that compiles it elsewhere).
#if !defined(FC_NO_XBMFONT_IMPLEMENTATION) && !defined(XBMFONT_IMPLEMENTATION)
#define XBMFONT_IMPLEMENTATION
#endif
#include "xbmfont.h"

static char *fc_strdup(const char *s)  {
    size_t n = strlen(s) + 1;
    char *d = malloc(n);

    if (d)
        memcpy(d, s, n);

    return d;
}

// ----------------------------
// Visual / behavior configuration
// Override these in your main program before including this file.
// ----------------------------

#ifndef FC_DEFAULT_WIDTH
#define FC_DEFAULT_WIDTH        500
#endif

#ifndef FC_DEFAULT_HEIGHT
#define FC_DEFAULT_HEIGHT       300
#endif

// Font and scale: any xbmfont font, e.g. #define FC_FONT xbf_fixed_10x20
// after including "fonts/xbf_fixed_10x20.h"; FC_FONT_SCALE 2 doubles it.
#ifndef FC_FONT
#include "fonts/xbf_fixed_6x13.h"
#define FC_FONT                 xbf_fixed_6x13
#endif
#ifndef FC_FONT_SCALE
#define FC_FONT_SCALE           1
#endif

// Font for the next dialog (x11_filechooser_font); NULL = FC_FONT
static const xbf_font *fc_font = NULL;
static int fc_font_scale = FC_FONT_SCALE;

// Sizes below (FC_DEFAULT_WIDTH, paddings, text positions ...) are for a
// 13 px font such as 6x13; they grow in step with a bigger font.
#define FCU(fc, x) (((x) * (fc)->unit + 6) / 13)

// Colors (as hex strings for parsing)
#ifndef FC_HEADER_BG_COLOR
#define FC_HEADER_BG_COLOR      "#222222"
#endif

#ifndef FC_HEADER_FG_COLOR
#define FC_HEADER_FG_COLOR      "#ffffff"
#endif

#ifndef FC_LIST_BG_COLOR
#define FC_LIST_BG_COLOR        "#222222"
#endif

#ifndef FC_LIST_FG_COLOR
#define FC_LIST_FG_COLOR        "#aaaaaa"
#endif

#ifndef FC_LIST_SEL_BG_COLOR
#define FC_LIST_SEL_BG_COLOR    "#666666"
#endif

#ifndef FC_LIST_SEL_FG_COLOR
#define FC_LIST_SEL_FG_COLOR    "#ffffff"
#endif

#ifndef FC_STATUS_BG_COLOR
#define FC_STATUS_BG_COLOR      "#222222"
#endif

#ifndef FC_STATUS_FG_COLOR
#define FC_STATUS_FG_COLOR      "#ffffff"
#endif

#ifndef FC_SEPARATOR_COLOR
#define FC_SEPARATOR_COLOR      "#666666"
#endif

#ifndef FC_HEADER_PADDING_Y
#define FC_HEADER_PADDING_Y     10
#endif

#ifndef FC_STATUS_PADDING_Y
#define FC_STATUS_PADDING_Y     10
#endif

#ifndef FC_LINE_EXTRA
#define FC_LINE_EXTRA           2	//not used
#endif

#ifndef FC_FILE_TEXT_X
#define FC_FILE_TEXT_X          10	//distance to left side of text in filearea
#endif

#ifndef FC_INFO_TEXT_X
#define FC_INFO_TEXT_X          300	//distance to left side of file info in filearea
#endif

#ifndef FC_DEFAULT_HELP_TEXT
#define FC_DEFAULT_HELP_TEXT \
    "[Esc]: Cancel [Enter]: Open [Backspace]: Up [Ctrl+H]: Hidden"
#endif

// Redraw after a resize only once the size has not changed for this long
#ifndef FC_RESIZE_SETTLE_MS
#define FC_RESIZE_SETTLE_MS     80
#endif

// Two clicks on the same entry within this time open it; one click selects
#ifndef FC_DOUBLE_CLICK_MS
#define FC_DOUBLE_CLICK_MS      400
#endif

// Letters typed within this time of each other make one name to jump to
#ifndef FC_TYPE_MS
#define FC_TYPE_MS              1000
#endif

// One directory entry. The type comes from the listing where possible,
// otherwise from stat(); the size from stat() the first time it is drawn, and
// then kept, so drawing and scrolling never touch the disk again.
typedef struct {
    char *name;
    signed char is_dir;     // 1 / 0, -1 = not known yet
    signed char stat_state; // 0 = not stat'ed yet, 1 = ok, -1 = stat failed
    long long size;         // -1 = not known
} FCEntry;

typedef struct {
    Display *dpy;
    Window win;
    GC gc;
    xbf_ctx *txt;           // xbmfont text context (one per X connection)
    Pixmap back_pixmap;
    Atom wm_delete_window;

    int width;
    int height;
    int line_height;
    int unit;               // text line height without spacing (13 = base size)

    char cwd[4096];
    FCEntry *files;         // grows as needed, no fixed limit
    int file_count;
    int file_cap;
    int selected;
    int scroll_offset;
    int visible_lines;

    // colors
    unsigned long header_bg;
    unsigned long header_fg;
    unsigned long list_bg;
    unsigned long list_fg;
    unsigned long list_sel_bg;
    unsigned long list_sel_fg;
    unsigned long status_bg;
    unsigned long status_fg;
    unsigned long sep_color;

    // configuration
    char title[256];
    char header_text[256];
    char filter_list[256];      // e.g. ".mid,.midi,.cmf" or "" for none
    FCMode mode;
    char help_text[256];

    char message[256];          // shown instead of help_text, "" = none
    int show_hidden;            // list names that start with "."
    int skipped_hidden;         // number of those left out
    int skipped_files;          // files left out by the filter or folder mode

    int clicked;                // click_time and click_index are set
    int click_index;            // the entry last clicked
    Time click_time;            // and when (server time)

    char typed[64];             // letters typed to jump to a name (UTF-8)
    Time typed_time;

    // result
    char result_path[4096];
    int done;
    int canceled;
} FCContext;

static unsigned long fc_alloc_color(Display *dpy, int screen,
                                    const char *spec,
                                    unsigned long fallback);
static int compare_files(const void *a, const void *b);
static int matches_filter(FCContext *fc, const char *name, int is_dir);
static int fc_init(FCContext *fc, const char *start_path,
                   const char *title, const char *header_text,
                   const char *filter_ext, FCMode mode, const char *help_text);
static int fc_enter(FCContext *fc, const char *path);
static void fc_say_error(FCContext *fc, int err, const char *what);
static void fc_load_files(FCContext *fc, const char *path);
static void fc_draw(FCContext *fc);
static void fc_handle_key(FCContext *fc, XKeyEvent *ev);
static void fc_handle_click(FCContext *fc, XButtonEvent *ev);
static void fc_activate(FCContext *fc);
static void fc_run(FCContext *fc);
static void fc_cleanup(FCContext *fc);
static void fc_set_window_icon(Display *dpy, Window win);



static unsigned long fc_alloc_color(Display *dpy, int screen,
                                    const char *spec,
                                    unsigned long fallback)
{
    XColor color;
    Colormap cmap = DefaultColormap(dpy, screen);

    if (XParseColor(dpy, cmap, spec, &color) &&
        XAllocColor(dpy, cmap, &color)) {
        return color.pixel;
    }

    fprintf(stderr, "xfileselect: cannot allocate color %s\n", spec);
    return fallback;
}

static int compare_files(const void *a, const void *b) {
    const FCEntry *ea = a, *eb = b;
    // "." (folder mode only) first, then "..", then folders, then files
    int ra = strcmp(ea->name, ".") == 0 ? 0 : strcmp(ea->name, "..") == 0 ? 1 : ea->is_dir > 0 ? 2 : 3;
    int rb = strcmp(eb->name, ".") == 0 ? 0 : strcmp(eb->name, "..") == 0 ? 1 : eb->is_dir > 0 ? 2 : 3;
    if (ra != rb) return ra - rb;
    int c = strcoll(ea->name, eb->name);
    return c ? c : strcmp(ea->name, eb->name);  // only equal names compare equal
}

static void fc_set_window_icon(Display *dpy, Window win) {
	unsigned long icon_data[] = {
    8, 8, // width, height
		0x00000000, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
		0x00000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000,
		0x00000000, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0xFFFFFFFF, 0x00000000,
		0x00000000, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0xFFFFFFFF, 0x00000000,
		0x00000000, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0xFFFFFFFF, 0x00000000,
		0x00000000, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0xFFFFFFFF, 0x00000000,
		0x00000000, 0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0xFFFFFFFF, 0x00000000,
		0x00000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000
	};
   
    int data_length = 2 + (8 * 8); // 2 (measure) + (width * height)

    Atom wm_icon = XInternAtom(dpy, "_NET_WM_ICON", False);
    Atom cardinal = XInternAtom(dpy, "CARDINAL", False);
    XChangeProperty(dpy, win, wm_icon, cardinal, 32, PropModeReplace, (unsigned char*)icon_data, data_length);
    XFlush(dpy); 
}

static int matches_filter(FCContext *fc, const char *name, int is_dir) {
    if (fc->filter_list[0] == '\0') return 1;
    if (is_dir) return 1;

    const char *ext = strrchr(name, '.');
    if (!ext) return 0;

    char buf[256];
    strncpy(buf, fc->filter_list, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    char *saveptr = NULL;
    char *tok = strtok_r(buf, ",", &saveptr);
    while (tok) {
        while (*tok == ' ' || *tok == '\t') tok++;
        if (*tok == '\0') {
            tok = strtok_r(NULL, ",", &saveptr);
            continue;
        }
        size_t n = strlen(tok);
        while (n > 0 && (tok[n - 1] == ' ' || tok[n - 1] == '\t')) tok[--n] = '\0';
        if (strcasecmp(ext, tok) == 0) return 1;
        tok = strtok_r(NULL, ",", &saveptr);
    }
    return 0;
}

static int fc_init(FCContext *fc, const char *start_path,
            const char *title, const char *header_text,
            const char *filter_ext, FCMode mode, const char *help_text)
{
    memset(fc, 0, sizeof(*fc));

    fc->dpy = XOpenDisplay(NULL);
    if (!fc->dpy) return -1;

    int screen = DefaultScreen(fc->dpy);

    {
        const xbf_font *f = fc_font ? fc_font : &FC_FONT;
        fc->unit = f->height * (fc_font ? fc_font_scale : FC_FONT_SCALE);
    }
    fc->width  = FCU(fc, FC_DEFAULT_WIDTH);
    fc->height = FCU(fc, FC_DEFAULT_HEIGHT);

    fc->win = XCreateSimpleWindow(fc->dpy,
                                  RootWindow(fc->dpy, screen),
                                  100, 100,
                                  fc->width, fc->height,
                                  1,
                                  BlackPixel(fc->dpy, screen),
                                  WhitePixel(fc->dpy, screen));
                                  
    fc->back_pixmap = XCreatePixmap(fc->dpy, fc->win,
                                fc->width, fc->height,
                                DefaultDepth(fc->dpy, screen));

    if (title) {
        strncpy(fc->title, title, sizeof(fc->title) - 1);
    } else {
        strncpy(fc->title, "Filechooser", sizeof(fc->title) - 1);
    }

    XStoreName(fc->dpy, fc->win, fc->title);
    XSetIconName(fc->dpy, fc->win, fc->title);

    XSelectInput(fc->dpy, fc->win,
                 ExposureMask | KeyPressMask |
                 ButtonPressMask | StructureNotifyMask);
    
    fc_set_window_icon(fc->dpy, fc->win);
    
    // --- NEW CODE: Tell X11 that we want to handle the close button (X) ourselves ---
	fc->wm_delete_window = XInternAtom(fc->dpy, "WM_DELETE_WINDOW", False);
	XSetWMProtocols(fc->dpy, fc->win, &fc->wm_delete_window, 1);

    fc->gc = XCreateGC(fc->dpy, fc->win, 0, NULL);

	fc->header_bg     = fc_alloc_color(fc->dpy, screen,
                             FC_HEADER_BG_COLOR,
                             WhitePixel(fc->dpy, screen));
	
	fc->header_fg     = fc_alloc_color(fc->dpy, screen,
                             FC_HEADER_FG_COLOR,
                             BlackPixel(fc->dpy, screen));
	
	fc->list_bg     = fc_alloc_color(fc->dpy, screen,
                             FC_LIST_BG_COLOR,
                             WhitePixel(fc->dpy, screen));
	
	fc->list_fg     = fc_alloc_color(fc->dpy, screen,
                             FC_LIST_FG_COLOR,
                             BlackPixel(fc->dpy, screen));

	fc->list_sel_bg     = fc_alloc_color(fc->dpy, screen,
                             FC_LIST_SEL_BG_COLOR,
                             BlackPixel(fc->dpy, screen));
	
	fc->list_sel_fg     = fc_alloc_color(fc->dpy, screen,
                             FC_LIST_SEL_FG_COLOR,
                             BlackPixel(fc->dpy, screen));
	
	fc->status_bg     = fc_alloc_color(fc->dpy, screen,
                             FC_STATUS_BG_COLOR,
                             BlackPixel(fc->dpy, screen));
	

	fc->status_fg     = fc_alloc_color(fc->dpy, screen,
                             FC_STATUS_FG_COLOR,
                             BlackPixel(fc->dpy, screen));

    fc->sep_color     = fc_alloc_color(fc->dpy, screen,
                             FC_SEPARATOR_COLOR,
                             WhitePixel(fc->dpy, screen));

    XSetWindowBackground(fc->dpy, fc->win, fc->list_bg);
                             
    XMapWindow(fc->dpy, fc->win);

    fc->txt = fc_font ? xbf_create(fc->dpy, fc->win, fc_font, fc_font_scale)
                      : xbf_create(fc->dpy, fc->win, &FC_FONT, FC_FONT_SCALE);
    if (!fc->txt) {
        fprintf(stderr, "xfileselect: could not upload the font\n");
        fc_cleanup(fc);
        return -1;
    }
    fc->line_height = xbf_line_height(fc->txt) + FCU(fc, 2);

    if (filter_ext) {
        strncpy(fc->filter_list, filter_ext, sizeof(fc->filter_list) - 1);
        fc->filter_list[sizeof(fc->filter_list) - 1] = '\0';
    } else {
        fc->filter_list[0] = '\0';
    }

    fc->mode = mode;

    if (header_text) {
        strncpy(fc->header_text, header_text, sizeof(fc->header_text) - 1);
        fc->header_text[sizeof(fc->header_text) - 1] = '\0';
    } else {
        fc->header_text[0] = '\0';
    }

    if (help_text) {
        strncpy(fc->help_text, help_text, sizeof(fc->help_text) - 1);
        fc->help_text[sizeof(fc->help_text) - 1] = '\0';
    } else {
        strncpy(fc->help_text, FC_DEFAULT_HELP_TEXT, sizeof(fc->help_text) - 1);
        fc->help_text[sizeof(fc->help_text) - 1] = '\0';
    }

    // Without a usable start folder, begin somewhere rather than not at all:
    // the working folder itself may have been deleted or unmounted
    if (!start_path || fc_enter(fc, start_path) != 0) {
        const char *home = getenv("HOME");
        if (start_path) fc_say_error(fc, errno, start_path);
        if (fc_enter(fc, ".") != 0 &&
            (!home || fc_enter(fc, home) != 0) &&
            fc_enter(fc, "/") != 0) {
            fc_cleanup(fc);
            return -1;
        }
    }

    fc_load_files(fc, fc->cwd);
    fc->done = 0;
    fc->canceled = 0;
    fc->result_path[0] = '\0';

    return 0;
}

// Select the entry with this name, in the middle of the window if it was not
// in view; the first entry if there is none
static void fc_select_name(FCContext *fc, const char *name) {
    fc->selected = 0;
    for (int i = 0; i < fc->file_count; i++) {
        if (strcmp(fc->files[i].name, name) != 0) continue;
        fc->selected = i;
        if (i < fc->scroll_offset || i >= fc->scroll_offset + fc->visible_lines)
            fc->scroll_offset = i - fc->visible_lines / 2;  // fc_draw limits it
        break;
    }
}

// Show an error in the status line until the next key or click
static void fc_say_error(FCContext *fc, int err, const char *what) {
    snprintf(fc->message, sizeof(fc->message), "%s: %.150s", strerror(err), what);
}

// dir + "/" + name into out; 0 if it fits, -1 if the path is too long
static int fc_join(char *out, size_t size, const char *dir, const char *name) {
    const char *sep = strcmp(dir, "/") == 0 ? "" : "/";
    int n = snprintf(out, size, "%s%s%s", dir, sep, name);
    return (n < 0 || (size_t)n >= size) ? -1 : 0;
}

// Make path the current folder; -1 (errno set) if that is not possible.
// path must not point into fc.
static int fc_enter(FCContext *fc, const char *path) {
    char real[sizeof(fc->cwd)];

    if (chdir(path) != 0) return -1;
    // getcwd() can fail, or give "(unreachable)/..." with an older glibc, on
    // a mount that was detached or moved; the path used is right then too
    if (getcwd(real, sizeof(real)) && real[0] == '/') {
        strcpy(fc->cwd, real);
    } else if (path[0] == '/' && strlen(path) < sizeof(fc->cwd)) {
        strcpy(fc->cwd, path);
    } else {
        errno = ENOENT;
        return -1;
    }
    return 0;
}

// To the parent folder. It is taken from the path, not from "..", so this
// also works when the current folder has been deleted or unmounted; a parent
// that is gone (or closed to us) as well is skipped. The folder that was left
// is selected.
static void fc_go_up(FCContext *fc) {
    char path[sizeof(fc->cwd)];
    char left[sizeof(fc->cwd)];
    strcpy(path, fc->cwd);

    do {
        char *slash = strrchr(path, '/');
        strcpy(left, slash ? slash + 1 : "");
        if (!slash || slash == path) strcpy(path, "/");
        else *slash = '\0';
        if (fc_enter(fc, path) == 0) {
            fc_load_files(fc, fc->cwd);
            fc_select_name(fc, left);
            return;
        }
    } while (path[1] != '\0');
    fc_say_error(fc, errno, path);
}

// ----------------------------
// Reading folders
// ----------------------------
// A 32-bit readdir() or stat() without large-file support fails with
// EOVERFLOW when an inode number does not fit in 32 bits, as on overlayfs
// (e.g. Bookworm Puppy), XFS or btrfs: the folder looks empty or ends early.
// uClibc built without UCLIBC_HAS_LFS has no 64-bit variant at all. So on
// Linux folders are read with the getdents64 system call (Linux 2.4 on),
// which always gives 64-bit inode numbers and the entry type, and a stat()
// that overflows is repeated with the stat64 system call (see fc_stat).
// The same approach as in tinyplayx; identifiers here are fc_ only, so a
// program that wraps opendir()/stat() itself before including this file
// still builds.

#define FC_DT_UNKNOWN   0
#define FC_DT_DIR       4
#define FC_DT_LNK       10

#if defined(__linux__) && defined(SYS_getdents64)
#define FC_GETDENTS64 1
// O_DIRECTORY is only a safety net here (getdents64 fails on anything but a
// folder); uClibc and old glibc define it only with _GNU_SOURCE.
#ifdef O_DIRECTORY
#define FC_O_DIRECTORY O_DIRECTORY
#else
#define FC_O_DIRECTORY 0
#endif
typedef struct {
    int fd, pos, len;
    union { char buf[8192]; long long align; } u;
} FCDir;

static FCDir *fc_dir_open(const char *path) {
    int fd = open(path, O_RDONLY | FC_O_DIRECTORY | O_NONBLOCK);
    if (fd < 0) return NULL;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    FCDir *d = malloc(sizeof(*d));
    if (!d) { close(fd); errno = ENOMEM; return NULL; }
    d->fd = fd;
    d->pos = d->len = 0;
    return d;
}

// Next entry name (valid until the next call) and its FC_DT_* type.
// NULL with errno 0 at the end, with errno set if reading failed.
static const char *fc_dir_next(FCDir *d, int *type) {
    // struct linux_dirent64: u64 d_ino, s64 d_off, u16 d_reclen,
    // u8 d_type, char d_name[] (0-terminated)
    unsigned short reclen;
    const char *r;

    if (d->pos >= d->len) {
        long n;
        do {
            errno = 0;
            n = syscall(SYS_getdents64, d->fd, d->u.buf, sizeof(d->u.buf));
        } while (n < 0 && errno == EINTR);  // FUSE and network file systems
        if (n <= 0) return NULL;
        d->len = (int)n;
        d->pos = 0;
    }
    r = d->u.buf + d->pos;
    memcpy(&reclen, r + 16, sizeof(reclen));
    if (reclen < 20 || d->pos + reclen > d->len) {
        d->len = 0;
        errno = EIO;
        return NULL;
    }
    d->pos += reclen;
    *type = (unsigned char)r[18];
    return r + 19;
}

static void fc_dir_close(FCDir *d) {
    close(d->fd);
    free(d);
}
#else
// Other systems: the C library
typedef DIR FCDir;

static FCDir *fc_dir_open(const char *path) { return opendir(path); }

static const char *fc_dir_next(FCDir *d, int *type) {
    struct dirent *e;
    errno = 0;
    e = readdir(d);
    if (!e) return NULL;
    *type = FC_DT_UNKNOWN;
#ifdef _DIRENT_HAVE_D_TYPE
    if (e->d_type == DT_DIR) *type = FC_DT_DIR;
    else if (e->d_type == DT_LNK) *type = FC_DT_LNK;
    else if (e->d_type != DT_UNKNOWN) *type = 8;   // some other known type
#endif
    return e->d_name;
}

static void fc_dir_close(FCDir *d) { closedir(d); }
#endif

// Folder or not, and the size (-1 = not known). Like stat(), but an EOVERFLOW
// (inode number or size too big for a 32-bit struct stat) is worked around.
// Nothing is opened for this: that needs read permission, and opening a
// device or pipe just to list it can have side effects.
static int fc_stat(const char *path, int *is_dir, long long *size) {
    struct stat st;
    char buf[4096 + 2];
    int n;

    if (stat(path, &st) == 0) {
        *is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
        *size = (long long)st.st_size;
        return 0;
    }
    if (errno != EOVERFLOW) return -1;

#if defined(__linux__) && defined(__i386__) && defined(SYS_stat64)
    {
        // The kernel's own struct stat64 (96 bytes, Linux 2.4 on), whatever
        // the C library offers: u32 st_mode at 16, s64 st_size at 44
        union { char buf[128]; long long align; } u;
        unsigned int mode;
        if (syscall(SYS_stat64, path, u.buf) == 0) {
            memcpy(&mode, u.buf + 16, sizeof(mode));
            memcpy(size, u.buf + 44, sizeof(*size));
            *is_dir = S_ISDIR(mode) ? 1 : 0;
            return 0;
        }
    }
#endif

    // Elsewhere: "name/" exists only if name is a folder
    n = snprintf(buf, sizeof(buf), "%s/", path);
    if (n < 0 || (size_t)n >= sizeof(buf)) { errno = ENAMETOOLONG; return -1; }
    *size = -1;
    if (access(buf, F_OK) == 0) *is_dir = 1;
    else if (errno == ENOTDIR) *is_dir = 0;
    else return -1;
    return 0;
}

// stat() an entry if that has not been done yet; caches type and size
static void fc_entry_stat(FCContext *fc, FCEntry *e) {
    if (e->stat_state != 0) return;

    char full[4096];
    int is_dir;
    if (fc_join(full, sizeof(full), fc->cwd, e->name) != 0) {
        errno = ENAMETOOLONG;
    } else if (fc_stat(full, &is_dir, &e->size) == 0) {
        e->stat_state = 1;
        e->is_dir = (signed char)is_dir;
        return;
    }
    e->stat_state = -1;
    if (e->is_dir < 0) e->is_dir = 0;
}

static int fc_entry_is_dir(FCContext *fc, FCEntry *e) {
    if (e->is_dir < 0) fc_entry_stat(fc, e);
    return e->is_dir > 0;
}

static void fc_free_files(FCContext *fc) {
    for (int i = 0; i < fc->file_count; i++) free(fc->files[i].name);
    fc->file_count = 0;
}

static void fc_release_files(FCContext *fc) {
    fc_free_files(fc);
    free(fc->files);
    fc->files = NULL;
    fc->file_cap = 0;
}

static int fc_add_entry(FCContext *fc, const char *name, int is_dir) {
    if (fc->file_count == fc->file_cap) {
        int cap = fc->file_cap ? fc->file_cap * 2 : 256;
        FCEntry *f = realloc(fc->files, (size_t)cap * sizeof(*f));
        if (!f) return -1;
        fc->files = f;
        fc->file_cap = cap;
    }
    char *n = fc_strdup(name);
    if (!n) return -1;
    FCEntry *e = &fc->files[fc->file_count++];
    e->name = n;
    e->is_dir = (signed char)is_dir;
    e->stat_state = 0;
    e->size = 0;
    return 0;
}

static void fc_load_files(FCContext *fc, const char *path) {
    fc_free_files(fc);
    fc->selected = 0;
    fc->scroll_offset = 0;
    fc->skipped_hidden = 0;
    fc->skipped_files = 0;
    fc->clicked = 0;            // the next click is a first one again
    fc->typed[0] = '\0';

    // In folder mode "." chooses the folder being shown
    if (fc->mode == FC_MODE_DIR)
        fc_add_entry(fc, ".", 1);
    fc_add_entry(fc, "..", 1);  // always there, also if the folder can't be read

    FCDir *dir = fc_dir_open(path);
    if (!dir) {
        fc_say_error(fc, errno, path);  // or it would look like an empty folder
        return;
    }

    const char *name;
    int type, err = 0;
    for (;;) {
        name = fc_dir_next(dir, &type);
        if (!name) { err = errno; break; }
        if (name[0] == '.' && (name[1] == '\0' ||
                               (name[1] == '.' && name[2] == '\0')))
            continue;
        if (name[0] == '.' && !fc->show_hidden) {
            fc->skipped_hidden++;
            continue;
        }

        // The type usually comes with the folder listing itself, which costs
        // no disk access; only symlinks and file systems that do not fill
        // it in need a stat() to tell directories from files.
        int is_dir = -1;
        if (type == FC_DT_DIR) is_dir = 1;
        else if (type != FC_DT_UNKNOWN && type != FC_DT_LNK) is_dir = 0;
        if (fc_add_entry(fc, name, is_dir) != 0) { err = ENOMEM; break; }

        // Folders are listed first, so the type is needed now; sizes are
        // looked up later, for the rows that get drawn.
        FCEntry *e = &fc->files[fc->file_count - 1];
        if (!fc_entry_is_dir(fc, e) &&
            (fc->mode == FC_MODE_DIR || !matches_filter(fc, e->name, 0))) {
            free(e->name);
            fc->file_count--;
            fc->skipped_files++;
        }
    }

    fc_dir_close(dir);
    if (err) fc_say_error(fc, err, path);   // the listing is not complete
    qsort(fc->files, fc->file_count, sizeof(FCEntry), compare_files);

    // Some union file systems, and folders that change while they are read,
    // can give the same name twice
    int kept = 0;
    for (int i = 0; i < fc->file_count; i++) {
        if (kept > 0 && strcmp(fc->files[kept - 1].name, fc->files[i].name) == 0)
            free(fc->files[i].name);
        else
            fc->files[kept++] = fc->files[i];
    }
    fc->file_count = kept;
}

// Heights of the part above the list (header text, if any, and the current
// path) and of the status line; returns the number of rows between them
static int fc_layout(FCContext *fc, int *top, int *status) {
    int lines = fc->header_text[0] != '\0' ? 2 : 1;
    *top = lines * fc->line_height + FCU(fc, FC_HEADER_PADDING_Y);
    *status = fc->line_height + FCU(fc, FC_STATUS_PADDING_Y);
    return (fc->height - *top - *status) / fc->line_height;
}

// "512 bytes", "1.5 KB" ... (1 KB = 1024 bytes). No floating point: small C
// libraries can be built without printf support for it.
static void fc_format_size(char *out, size_t n, long long size) {
    static const char *const unit[] = { "KB", "MB", "GB", "TB", "PB", "EB" };
    int u = -1, rest = 0;

    if (size < 1024) {
        snprintf(out, n, "%d byte%s", (int)size, size == 1 ? "" : "s");
        return;
    }
    while (size >= 1024) {
        rest = (int)(size % 1024);
        size /= 1024;
        u++;
    }
    rest = (rest * 10 + 512) / 1024;        // tenths, rounded
    if (rest == 10) { rest = 0; size++; }
    if (size == 1024 && u < 5) { size = 1; u++; }
    snprintf(out, n, "%d.%d %s", (int)size, rest, unit[u]);
}

// What the listing leaves out, so a folder does not look emptier than it is
static void fc_format_skipped(FCContext *fc, char *out, size_t n) {
    char files[48] = "", hidden[32] = "";
    if (fc->skipped_files > 0)
        snprintf(files, sizeof(files), "%d file%s not shown", fc->skipped_files,
                 fc->skipped_files == 1 ? "" : "s");
    if (fc->skipped_hidden > 0)
        snprintf(hidden, sizeof(hidden), "%d hidden", fc->skipped_hidden);
    snprintf(out, n, "%s%s%s", files, files[0] && hidden[0] ? ", " : "", hidden);
}

static void fc_draw(FCContext *fc) {
    //XClearWindow(fc->dpy, fc->win);
    Drawable d = fc->back_pixmap;

    // Fill background
    XSetForeground(fc->dpy, fc->gc, fc->list_bg);
    XFillRectangle(fc->dpy, d, fc->gc, 0, 0, fc->width, fc->height);
    

    int line_height = fc->line_height;
    int header_height, status_line_height;
    fc->visible_lines = fc_layout(fc, &header_height, &status_line_height);

    if (fc->file_count <= 0) {
        fc->scroll_offset = 0;
        fc->selected = 0;
    } else {
        if (fc->selected >= fc->file_count)
            fc->selected = fc->file_count - 1;
        // The selected entry is always on screen, so Enter never acts on
        // something that can't be seen
        if (fc->visible_lines > 0 &&
            fc->selected >= fc->scroll_offset + fc->visible_lines)
            fc->scroll_offset = fc->selected - fc->visible_lines + 1;
        if (fc->selected < fc->scroll_offset)
            fc->scroll_offset = fc->selected;
        if (fc->scroll_offset > fc->file_count - fc->visible_lines)
            fc->scroll_offset = fc->file_count - fc->visible_lines;
        if (fc->scroll_offset < 0)
            fc->scroll_offset = 0;
    }
    
    unsigned long sep_color = fc->sep_color;

    // Header text (if any), and below it the current folder
    XSetForeground(fc->dpy, fc->gc, fc->header_bg);
    XFillRectangle(fc->dpy, d, fc->gc, 0, 0, fc->width, header_height);
    int text_y = line_height + FCU(fc, 2);
    if (fc->header_text[0] != '\0') {
        xbf_draw_fit(fc->txt, d, FCU(fc, 10), text_y, fc->header_fg,
                     fc->header_text, fc->width - FCU(fc, 20), XBF_CUT_END);
        text_y += line_height;
    }

    // At the right: how much is left out. The path gets the rest, but at
    // least half of the width.
    char skipped[96];
    fc_format_skipped(fc, skipped, sizeof(skipped));
    int path_width = fc->width - FCU(fc, 20);
    if (skipped[0] != '\0') {
        int w = xbf_fit_width(fc->txt, skipped, path_width / 2);
        xbf_draw_fit(fc->txt, d, fc->width - FCU(fc, 10) - w, text_y,
                     fc->list_fg, skipped, path_width / 2, XBF_CUT_END);
        path_width -= w + 2 * xbf_char_width(fc->txt);
    }
    xbf_draw_fit(fc->txt, d, FCU(fc, 10), text_y, fc->header_fg,
                 fc->cwd, path_width, XBF_CUT_MIDDLE);

    // Separator between header and file area
    XSetForeground(fc->dpy, fc->gc, sep_color);
    XFillRectangle(fc->dpy, d, fc->gc, 0, header_height - 1, fc->width, 1);

    int list_y_start = header_height;

    // Draw file list
    for (int i = 0; i < fc->visible_lines; i++) {
        int file_index = i + fc->scroll_offset;
        if (file_index >= fc->file_count) break;

        int y = list_y_start + (i + 1) * line_height;
        unsigned long fg;

        if (file_index == fc->selected) {
            XSetForeground(fc->dpy, fc->gc, fc->list_sel_bg);
            XFillRectangle(fc->dpy, d, fc->gc,
                           0, y - line_height + FCU(fc, 2), fc->width, line_height);
            fg = fc->list_sel_fg;
        } else {
            fg = fc->list_fg;
        }

        FCEntry *e = &fc->files[file_index];
        char info[64] = "";
        const char *label = e->name;
        fc_entry_stat(fc, e);   // no-op after the first time
        if (fc->mode == FC_MODE_DIR && strcmp(e->name, ".") == 0) {
            label = "[Choose this folder]";
        } else if (e->stat_state > 0) {
            if (e->is_dir) {
                snprintf(info, sizeof(info), "<DIR>");
            } else if (e->size >= 0) {
                fc_format_size(info, sizeof(info), e->size);
            } else {
                snprintf(info, sizeof(info), "?");
            }
        } else {
            snprintf(info, sizeof(info), "?");
        }

        // A long name is shortened in the middle, so its extension stays visible
        xbf_draw_fit(fc->txt, d, FCU(fc, FC_FILE_TEXT_X), y, fg, label,
                     FCU(fc, FC_INFO_TEXT_X - FC_FILE_TEXT_X) - xbf_char_width(fc->txt),
                     XBF_CUT_MIDDLE);
        xbf_draw_fit(fc->txt, d, FCU(fc, FC_INFO_TEXT_X), y, fg, info,
                     fc->width - FCU(fc, FC_INFO_TEXT_X + 10), XBF_CUT_END);
    }

    // Scroll bar (only shows the position), if there is more than fits
    if (fc->visible_lines > 0 && fc->file_count > fc->visible_lines) {
        int w = FCU(fc, 4), track = fc->visible_lines * line_height;
        int bar = (int)((long long)track * fc->visible_lines / fc->file_count);
        if (bar < FCU(fc, 10)) bar = FCU(fc, 10);
        if (bar > track) bar = track;
        int bar_y = (int)((long long)(track - bar) * fc->scroll_offset /
                          (fc->file_count - fc->visible_lines));
        XSetForeground(fc->dpy, fc->gc, fc->list_bg);
        XFillRectangle(fc->dpy, d, fc->gc, fc->width - w - 2, list_y_start,
                       w + 2, track + FCU(fc, 2));
        XSetForeground(fc->dpy, fc->gc, fc->list_fg);
        XFillRectangle(fc->dpy, d, fc->gc, fc->width - w,
                       list_y_start + FCU(fc, 2) + bar_y, w, bar);
    }
    
    // Separator between file area and status
    int status_y = fc->height - status_line_height;
    XSetForeground(fc->dpy, fc->gc, sep_color);
    XFillRectangle(fc->dpy, d, fc->gc,
                   0, status_y - 1, fc->width, 1);

    // Draw status line
    XSetForeground(fc->dpy, fc->gc, fc->status_bg);
    XFillRectangle(fc->dpy, d, fc->gc,
                   0, status_y, fc->width, status_line_height);
    xbf_draw_fit(fc->txt, d, FCU(fc, 10), fc->height - FCU(fc, 6), fc->status_fg,
                 fc->message[0] ? fc->message : fc->help_text, fc->width - FCU(fc, 20), XBF_CUT_END);
                
    // Finally copy to window
    XCopyArea(fc->dpy, d, fc->win, fc->gc,
              0, 0, fc->width, fc->height, 0, 0);
    XFlush(fc->dpy);
}

// Enter or double click on the selected entry: open a folder, or choose the entry
static void fc_activate(FCContext *fc) {
    if (fc->selected < 0 || fc->selected >= fc->file_count) return;

    FCEntry *e = &fc->files[fc->selected];
    char path[4096];
    int is_dir;
    long long size;

    if (fc->mode == FC_MODE_DIR && strcmp(e->name, ".") == 0) {
        if (fc_stat(fc->cwd, &is_dir, &size) != 0) {    // deleted, unmounted
            fc_say_error(fc, errno, fc->cwd);
            return;
        }
        strcpy(fc->result_path, fc->cwd);   // both are 4096 bytes
        fc->done = 1;
        fc->canceled = 0;
        return;
    }

    if (strcmp(e->name, "..") == 0) {
        fc_go_up(fc);
        return;
    }

    if (fc_join(path, sizeof(path), fc->cwd, e->name) != 0) {
        fc_say_error(fc, ENAMETOOLONG, e->name);
        return;
    }

    // Look again: it may be gone, or something else by now
    e->stat_state = 0;
    fc_entry_stat(fc, e);

    if (e->is_dir > 0) {
        if (fc_enter(fc, path) == 0)
            fc_load_files(fc, fc->cwd);
        else
            fc_say_error(fc, errno, e->name);
    } else if (fc->mode == FC_MODE_FILE) {
        if (e->stat_state < 0) {            // e.g. a broken symlink
            fc_say_error(fc, errno, e->name);
            return;
        }
        strcpy(fc->result_path, path);      // fits: same size as path
        fc->done = 1;
        fc->canceled = 0;
    }
}

// Mouse wheel. The selection moves along where it would leave the window.
static void fc_scroll(FCContext *fc, int delta) {
    int max = fc->file_count - fc->visible_lines;
    int offset = fc->scroll_offset + delta;

    if (fc->visible_lines <= 0) return;
    if (offset > max) offset = max;
    if (offset < 0) offset = 0;
    fc->scroll_offset = offset;
    if (fc->selected < offset)
        fc->selected = offset;
    if (fc->selected >= offset + fc->visible_lines)
        fc->selected = offset + fc->visible_lines - 1;
}

// Does name start with typed, ignoring case? For ASCII and the Latin-1 letters
// (two bytes in UTF-8, 0xC3 first), whatever the locale.
static int fc_starts_with(const char *name, const char *typed) {
    unsigned char prev = 0;
    for (; *typed; name++, typed++) {
        unsigned char a = (unsigned char)*name, b = (unsigned char)*typed;
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (prev == 0xC3) {
            if (a >= 0x80 && a <= 0x9E && a != 0x97) a += 32;
            if (b >= 0x80 && b <= 0x9E && b != 0x97) b += 32;
        }
        if (a != b) return 0;
        prev = b;
    }
    return 1;
}

// Select the first name that starts with typed, searching from entry `from`
// and round to the top; 0 if there is none
static int fc_jump(FCContext *fc, const char *typed, int from) {
    for (int n = 0; n < fc->file_count; n++) {
        int i = (from + n) % fc->file_count;
        const char *name = fc->files[i].name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;
        if (fc_starts_with(name, typed)) {
            fc->selected = i;
            return 1;
        }
    }
    return 0;
}

// A letter was typed (Latin-1, as XLookupString gives it): jump to a name
static void fc_type(FCContext *fc, unsigned char c, Time time) {
    size_t len = strlen(fc->typed);
    char first[3];
    int found;

    // X times are 32 bits and wrap around
    if ((unsigned int)(time - fc->typed_time) >= (unsigned int)FC_TYPE_MS) len = 0;
    if (c == ' ' && len == 0) return;
    if (len + 3 > sizeof(fc->typed)) return;
    fc->typed_time = time;
    if (c >= 0x80) {
        fc->typed[len++] = (char)(0xC0 | (c >> 6));
        fc->typed[len++] = (char)(0x80 | (c & 0x3F));
    } else {
        fc->typed[len++] = (char)c;
    }
    fc->typed[len] = '\0';

    // A first letter goes on from the selected entry, so typing it again later
    // finds the next one; more letters narrow down, so that entry may stay
    size_t n = (unsigned char)fc->typed[0] >= 0x80 ? 2 : 1;
    found = fc_jump(fc, fc->typed, fc->selected + (len == n));
    if (!found) {
        // The same letter again and again, quickly: also the next one
        size_t i = n;
        while (i < len && fc->typed[i] == fc->typed[i - n]) i++;
        if (i == len) {
            memcpy(first, fc->typed, n);
            first[n] = '\0';
            found = fc_jump(fc, first, fc->selected + 1);
        }
    }
    snprintf(fc->message, sizeof(fc->message), "%s: %s",
             found ? "Jump to" : "No name starts with", fc->typed);
}

// Show or leave out names that start with "."; the selection stays if it can
static void fc_toggle_hidden(FCContext *fc) {
    char *name = NULL;
    int offset = fc->scroll_offset;
    if (fc->selected < fc->file_count)
        name = fc_strdup(fc->files[fc->selected].name);
    fc->show_hidden = !fc->show_hidden;
    fc_load_files(fc, fc->cwd);
    fc->scroll_offset = offset;
    fc_select_name(fc, name ? name : "");
    free(name);
}

static void fc_handle_key(FCContext *fc, XKeyEvent *ev) {
    char text[8];
    KeySym key = NoSymbol;
    int n = XLookupString(ev, text, sizeof(text), &key, NULL);  // minds NumLock
    int page = fc->visible_lines > 2 ? fc->visible_lines - 1 : 1;
    int move = 0;

    if (IsModifierKey(key)) return;
    fc->message[0] = '\0';

    switch (key) {
    case XK_Escape:
        fc->done = 1;
        fc->canceled = 1;
        return;
    case XK_Return:    case XK_KP_Enter:     fc_activate(fc); return;
    case XK_BackSpace:                       fc_go_up(fc); return;
    case XK_Up:        case XK_KP_Up:        move = -1; break;
    case XK_Down:      case XK_KP_Down:      move = 1; break;
    case XK_Page_Up:   case XK_KP_Page_Up:   move = -page; break;
    case XK_Page_Down: case XK_KP_Page_Down: move = page; break;
    case XK_Home:      case XK_KP_Home:      move = -fc->file_count; break;
    case XK_End:       case XK_KP_End:       move = fc->file_count; break;
    default:
        if (ev->state & ControlMask) {
            if (key == XK_h || key == XK_H) fc_toggle_hidden(fc);
        } else if (!(ev->state & Mod1Mask) && n == 1 &&
                   ((unsigned char)text[0] & 0x7F) >= 0x20 && text[0] != 0x7F) {
            fc_type(fc, (unsigned char)text[0], ev->time);
        }
        return;
    }

    // fc_draw scrolls the selection into view
    fc->typed[0] = '\0';
    fc->selected += move;
    if (fc->selected >= fc->file_count) fc->selected = fc->file_count - 1;
    if (fc->selected < 0) fc->selected = 0;
}

// One click selects, a second one on the same entry opens it
static void fc_handle_click(FCContext *fc, XButtonEvent *ev) {
    int line_height = fc->line_height;
    int list_y_start, status_line_height;
    int rows = fc_layout(fc, &list_y_start, &status_line_height);

    int y_rel = ev->y - list_y_start;
    if (y_rel < 0) return; // clicked in header

    int idx = y_rel / line_height;
    if (idx >= rows) return; // clicked in status

    int file_idx = idx + fc->scroll_offset;
    if (file_idx < 0 || file_idx >= fc->file_count) return;

    // X times are 32 bits and wrap around
    int is_double = fc->clicked && fc->click_index == file_idx &&
                    (unsigned int)(ev->time - fc->click_time) <
                    (unsigned int)FC_DOUBLE_CLICK_MS;
    fc->clicked = !is_double;
    fc->click_index = file_idx;
    fc->click_time = ev->time;

    fc->message[0] = '\0';
    fc->typed[0] = '\0';
    fc->selected = file_idx;
    if (is_double) fc_activate(fc);
}

// gettimeofday, not clock_gettime: that needs -lrt with older C libraries
static long long fc_now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long long)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

static void fc_apply_size(FCContext *fc, int w, int h) {
    if (w == fc->width && h == fc->height && fc->back_pixmap) return;
    fc->width  = w;
    fc->height = h;
    if (fc->back_pixmap)
        XFreePixmap(fc->dpy, fc->back_pixmap);
    fc->back_pixmap = XCreatePixmap(fc->dpy, fc->win, fc->width, fc->height,
                                    DefaultDepth(fc->dpy, DefaultScreen(fc->dpy)));
}

// Events are handled in batches: everything already queued is processed first
// and the window is drawn once afterwards. While the window is being resized,
// the old picture is kept (exposed parts are just copied from the back buffer)
// and the real redraw happens when no new size has arrived for
// FC_RESIZE_SETTLE_MS.
static void fc_run(FCContext *fc) {
    int need_draw = 1;
    int resize_pending = 0, new_w = fc->width, new_h = fc->height;
    long long resize_deadline = 0;
    int xfd = ConnectionNumber(fc->dpy);

    XEvent ev;
    while (!fc->done) {
        if (XPending(fc->dpy) == 0) {
            if (resize_pending) {
                long long left = resize_deadline - fc_now_ms();
                if (left > FC_RESIZE_SETTLE_MS) left = 0;  // clock was set back
                if (left > 0) {
                    struct pollfd pfd = { xfd, POLLIN, 0 };
                    XFlush(fc->dpy);
                    // wake on the next event (e.g. a newer size) or when
                    // the size has settled; either way, look again
                    poll(&pfd, 1, (int)left);
                    continue;
                }
                fc_apply_size(fc, new_w, new_h);
                resize_pending = 0;
                need_draw = 1;
            }
            if (need_draw) {
                fc_draw(fc);
                need_draw = 0;
            }
        }

        XNextEvent(fc->dpy, &ev);

        switch (ev.type) {
        case ClientMessage:
            // the window's close button
            if ((Atom)ev.xclient.data.l[0] == fc->wm_delete_window) {
                fc->done = 1;
                fc->canceled = 1;
            }
            break;
        case Expose:
            // one redraw for the whole series of Expose events
            if (ev.xexpose.count != 0) break;
            if (resize_pending) {
                // cheap: show the last picture until the size has settled
                XCopyArea(fc->dpy, fc->back_pixmap, fc->win, fc->gc,
                          0, 0, fc->width, fc->height, 0, 0);
            } else {
                need_draw = 1;
            }
            break;
        case KeyPress:
            fc_handle_key(fc, &ev.xkey);
            need_draw = 1;
            break;
        case ButtonPress:
            if (ev.xbutton.button == Button1) {
                fc_handle_click(fc, &ev.xbutton);
            } else if (ev.xbutton.button == Button4) {
                fc_scroll(fc, -1);
            } else if (ev.xbutton.button == Button5) {
                fc_scroll(fc, 1);
            }
            need_draw = 1;
            break;
        case ConfigureNotify:
            // also sent when the window is only moved: ignore that
            if (ev.xconfigure.width == new_w &&
                ev.xconfigure.height == new_h)
                break;
            new_w = ev.xconfigure.width;
            new_h = ev.xconfigure.height;
            if (new_w == fc->width && new_h == fc->height) {
                resize_pending = 0;     // back to the size already drawn
            } else {
                resize_pending = 1;
                resize_deadline = fc_now_ms() + FC_RESIZE_SETTLE_MS;
            }
            break;
        }
    }
}

static void fc_cleanup(FCContext *fc) {
    fc_release_files(fc);

    if (!fc->dpy) return;
    if (fc->back_pixmap) {
		XFreePixmap(fc->dpy, fc->back_pixmap);
		fc->back_pixmap = None;
	}

    xbf_free(fc->txt);          // NULL-safe
    if (fc->gc) XFreeGC(fc->dpy, fc->gc);
    if (fc->win) XDestroyWindow(fc->dpy, fc->win);
    XCloseDisplay(fc->dpy);
    fc->dpy = NULL;
}

// Public API
void x11_filechooser_font(const xbf_font *font, int scale)
{
    fc_font = font;
    fc_font_scale = scale < 1 ? 1 : scale;
}

char *x11_filechooser(const char *start_path,
                      const char *title,
                      const char *header_text,
                      const char *filter_ext,
                      FCMode mode,
                      const char *help_text)
{
    FCContext fc;
    if (fc_init(&fc, start_path, title, header_text,
                filter_ext, mode, help_text) != 0) {
        return NULL;
    }

    fc_run(&fc);

    char *result = NULL;
    if (!fc.canceled && fc.result_path[0] != '\0') {
        result = fc_strdup(fc.result_path);
    }

    fc_cleanup(&fc);
    return result;
}

#ifdef STANDALONE
int main(void) {
    char *path = x11_filechooser(
        NULL,
        "Filemanager",
        "Select a file",      // header_text
        NULL,
        FC_MODE_FILE,
        NULL
    );
    if (path) {
        printf("Selected file: %s\n", path);
        free(path);
    } else {
        printf("No file selected.\n");
    }
    return 0;
}
#endif
