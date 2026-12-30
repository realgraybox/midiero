# Making a release

1. Set the version in `VERSION` and update `RELEASE_NOTES.md`; merge them.

2. Tag the merged commit and push the tag:

       git tag -a 1.1.2 -m "midiero 1.1.2"
       git push origin 1.1.2

3. On the build machine, from a clean checkout of the tag:

       git checkout 1.1.2 && make clean

   32-bit musl, static, with i386-musl-kit
   (https://github.com/realgraybox/i386-musl-kit):

       make release CC=i386-musl-gcc

   Add `UPX=1` for a UPX-packed program (needs `upx`), `THREAD=1` for the
   threaded build. The run leaves
   `midiero-VERSION-linux-ARCH-LIBC-LINKAGE.tar.gz` and its `.sha256` in
   the top directory, and prints BUILDINFO: check that it names the tag
   and has no "with local changes".

   A 64-bit glibc dynamic build is made the same way on a 64-bit system
   (build on the oldest system it should run on: BUILDINFO says which
   glibc it needs). The static build runs on 64-bit systems too, so it
   is optional.

4. Source archive, from the same checkout:

       make dist

5. On GitHub, create the release from the tag, paste `RELEASE_NOTES.md`
   as its description, and attach:

   - the binary archive(s) and their `.sha256` files,
   - `midiero-VERSION-src.tar.gz` and its `.sha256`.

   A static build with uClibc or glibc instead of musl also needs the
   source archive of that C library (the version named in BUILDINFO): the
   LGPL asks that it is offered together with a binary that contains it.

## Licenses in the binary archives

`make release` puts these next to the program:

| file | why |
|---|---|
| `LICENSE` | midiero's own code and the bundled parts: zlib |
| `NOTICE` | every part in the program, its license, where the source is; the TinyALSA BSD notice, which binaries must carry |
| `licenses/musl.txt` | static musl builds: musl's notices, which must come with copies |
| `licenses/LGPL-2.1.txt` | static uClibc or glibc builds: the C library linked in |
| `licenses/X11-libs.txt` | static builds: libX11 and friends, whose MIT notices must come with copies |

For those last builds, the LGPL's relinking requirement is met by the tag and the source archive
on the same release page as the binary.
