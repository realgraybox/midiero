# midiero 1.1.2

midiero plays MIDI files and shows the music as it sounds: as notes on a
treble and bass staff, or as falling blocks. Mute or solo any channel,
slow a song down without changing its pitch, and see which instrument
each channel plays. One small program for X11 on Linux, with its own
synthesizer and General MIDI bank built in.

## Downloads

| file | for |
|---|---|
| `midiero-1.1.2-linux-i386-musl-static.tar.gz` | any 32-bit or 64-bit x86 Linux with X11: static, needs no libraries |
| `midiero-1.1.2-src.tar.gz` | the source it was built from |
| `*.sha256` | SHA-256 checksum of each archive: `sha256sum -c FILE.sha256` |

The binary archive holds `midiero` (about 280 KB), INSTALL, README,
NOTICE, the licenses, BUILDINFO (how it was built) and SHA256SUMS.

## What's new since 1.1.1

- Security: a damaged `.sf2` SoundFont could corrupt midiero's memory.
  Please replace older versions, above all if you load SoundFonts from
  the internet.
- Quiet notes on Synth Bass 1, Muted Trumpet, French Horn, Brass Section
  and Synth Brass 1 of the built-in bank sound softer, as they should.
  SoundFonts that ask for the same, such as FluidR3's brass, get it too.
- MacBinary MIDI files are read, and MIDI files damaged by a text transfer
  are repaired.
- A silence of more than 32 seconds inside a song, as damaged files can
  have, is shortened.
- An updated file chooser.
- The static build is now made with musl instead of uClibc.

## What's new since 1.1.0
 
- Folders on overlayfs, XFS and btrfs (e.g. Puppy Linux) can be browsed in
  the 32-bit build; symlinked files show as files.

## What's new since 1.0.0

**Sound**

- A new built-in General MIDI bank: mmidi's v1 bank of synthesized waves,
  public domain, made in memory at start-up in about 0.2 s. It makes the
  program about 140 KB smaller.
- A new synthesizer and MIDI reader, mmidi, in place of TinySoundFont and
  TinyMidiLoader: SoundFont 2 with each bank's own reverb and chorus;
  MIDI files of format 0, 1 and 2 and RIFF RMID. Format 2 songs keep each
  channel's instrument from one sequence to the next.
- PulseAudio and PipeWire: midiero plays through the desktop sound server
  when there is one, so other programs can play at the same time. It
  falls back to OSS (/dev/dsp) and then ALSA directly.
- Sound card choice for OSS and ALSA: the default card from the ALSA
  configuration, or `AUDIO_TINYALSA_CARD` / `AUDIO_OSS_DEVICE`.
- OSS drivers with very large fragments (ALSA's OSS emulation on Intel
  HDA) no longer make the picture jerky or speed changes slow.
- Even loudness across instruments, and a limiter that keeps peaks from
  clipping.
- If the sound server stops playing (another program holds the sound
  card), midiero stops after 2 s instead of hanging.

**Picture**

- Notes and sound stay together in both the threaded and the
  single-threaded build: the delay of the sound card or sound server is
  measured and allowed for.
- Smooth picture and sound while the window is moved, resized or made
  fullscreen: midiero never waits for the X server.
- Faster drawing.
- New text drawing with fonts built into the program (xbmfont): the same
  look on every X server, and song and file names in UTF-8 or old 8-bit
  encodings show right.
- Everything scales with the window - text, sidebar, staff, notes and
  lines - so a 4K screen shows the same layout as an 800x600 window. `+`
  and `-` choose the size, `A` lets it follow the window again.
- The legend shows what each channel plays right now, also when a song
  changes instruments along the way.
- A faster file chooser.

**Other**

- Fixes for races, MIDI handling and a hang.
- `midiero --version`; the version is also in the window title.
- `make DEBUG_TIMING=1` prints timing of the main loop and the sound
  output, for tracking down jerky playback.

## License

midiero's own code is under the zlib license, and so are the bundled
mmidi, audio, xbmfont and xfileselect. The built-in bank and the fonts are
public domain; the TinyALSA part of the sound output is BSD licensed. The
static build also contains musl (MIT) and Xlib (MIT/X11). NOTICE in the
archive lists all the code in it and its licenses.
