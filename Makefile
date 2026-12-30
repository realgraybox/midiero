CC   = gcc

BINDIR = /usr/bin

VERSION := $(shell cat VERSION)

TARGET_MACHINE := $(shell $(CC) -dumpmachine)

# i386 with SSE2 maths (CFLAGS="-msse2 -mfpmath=sse" in the environment) needs
# a 16-byte aligned stack: -mstackrealign on gcc 4.2 and later, else every
# frame kept 16-byte aligned (gcc 3.4 of uClibc toolchains). No cost on x87.
I386_CFLAGS = $(shell $(CC) -mstackrealign -E -x c /dev/null >/dev/null 2>&1 && echo -mstackrealign || echo -mpreferred-stack-boundary=4)

ifeq ($(findstring x86_64,$(TARGET_MACHINE)),x86_64)

ELF_FORMAT = elf64-x86-64
ELF_ARCH   = i386:x86-64

else ifneq ($(findstring i386,$(TARGET_MACHINE)),)
	
ELF_ARCH   = i386
STATIC = -static
CFLAGS += -DCLOCK_MONOTONIC=CLOCK_REALTIME
ARCH_CFLAGS = $(I386_CFLAGS)

else ifneq ($(findstring i686,$(TARGET_MACHINE)),)

ELF_FORMAT = elf32-i386
ELF_ARCH   = i386
ARCH_CFLAGS = $(I386_CFLAGS)

else

$(error Unsupported target: $(TARGET_MACHINE))

endif

SRCS = midiero.c mmidi/mmidi.c mmidi/mmmodel.c mmidi/v1bank/mksf2.c audio/audio.c audio/pcm.c

OBJS= $(SRCS:.c=.o)

TARGET = midiero

CFLAGS += -Os -Wall -Wshadow -Wextra -Wno-deprecated-declarations \
			--std=gnu99 -ffunction-sections -fdata-sections \
			-I./audio -I./xfileselect -I./mmidi -I./mmidi/v1bank -I./xbmfont -DAUDIO_HAVE_PULSE -DAUDIO_PULSE_APP_NAME="\"midiero\"" -DAUDIO_PULSE_LATENCY_MS=120 -DAUDIO_PULSE_PERIOD_MS=20 -DAUDIO_HAVE_OSS -DAUDIO_HAVE_TINYALSA \
			-DMM_NO_MODELS -DMM_NO_OSS -DMIDIERO_VERSION="\"$(VERSION)\""
# mmidi (mmidi/): .sf2 banks only, midiero has its own audio output. More
# options (-DMM_NO_REVERB, -DMM_NO_CHORUS, -DMAXVOICE=n): see mmidi/README.md.
# The built-in bank is made at start-up by mmidi v1's bank generator
# (mmidi/v1bank/, no main()); its tables use short initializers, so that
# warning is off for it.
			
# make DEBUG_TIMING=1 : the single-threaded build prints main-loop/audio timing to stderr
ifeq ($(DEBUG_TIMING),1)
CFLAGS += -DDEBUG_TIMING
endif

LDFLAGS += $(STATIC) -Wl,--gc-sections,--sort-common,-s -lX11 -lm

# make SMALL_FONTS=1 : only the 6x13 font (scaled on large screens), about 17 KB smaller
ifeq ($(SMALL_FONTS),1)
CFLAGS += -DMIDIERO_SMALL_FONTS
endif

THREAD ?= 0
ifeq ($(THREAD),1)
CFLAGS  += -DTHREAD
LDFLAGS += -lpthread
endif

# last of all: once CFLAGS is overridden, plain "CFLAGS +=" lines below it are ignored
override CFLAGS += $(ARCH_CFLAGS)

.PHONY: all clean install release dist

all:  $(TARGET)

# The tables in gm_tables.h use short initializers, which -Wextra warns about.
# gcc 4.1 and later can switch just that warning off; older ones (some
# uClibc toolchains) do not know the option, so that file is built without
# -Wextra instead.
NO_MFI := $(shell $(CC) -Werror -Wno-missing-field-initializers -c -x c /dev/null -o /dev/null 2>/dev/null && echo yes)
ifeq ($(NO_MFI),yes)
mmidi/v1bank/mksf2.o: CFLAGS += -DMKSF2_NO_MAIN -Wno-missing-field-initializers
else
mmidi/v1bank/mksf2.o: override CFLAGS := $(filter-out -Wextra -W,$(CFLAGS)) -DMKSF2_NO_MAIN
endif
mmidi/v1bank/mksf2.o midiero.o: mmidi/v1bank/mksf2.h
mmidi/v1bank/mksf2.o: mmidi/v1bank/gm_tables.h

$(TARGET): $(OBJS)
	$(CC) -o $@ $^ $(LDFLAGS) $(CFLAGS)
	
install: $(TARGET)
	install -d $(DESTDIR)$(BINDIR)
	install -m 755 $(TARGET) $(DESTDIR)$(BINDIR)/

clean:
	rm -f $(TARGET) $(OBJS)
	rm -rf build

# Binary release of this build: midiero-VERSION-linux-ARCH-LIBC-LINKAGE.tar.gz
# and its .sha256, in the top directory, with README, LICENSE, NOTICE,
# INSTALL, the licenses a static build needs, BUILDINFO and SHA256SUMS.
# Build from a clean tree at the release tag (make clean first), with the
# options you want to ship. See RELEASING.md.
UPX ?= 0
SHA256SUM ?= sha256sum
release: $(TARGET)
	@VERSION="$(VERSION)" CC="$(CC)" O=build STATIC="$(if $(STATIC),1,0)" UPX="$(UPX)" \
	 SHA256SUM="$(SHA256SUM)" CFLAGS="$(CFLAGS)" LDFLAGS="$(LDFLAGS)" \
	 OPTIONS="THREAD=$(THREAD) SMALL_FONTS=$(if $(SMALL_FONTS),$(SMALL_FONTS),0) DEBUG_TIMING=$(if $(DEBUG_TIMING),$(DEBUG_TIMING),0)" \
	 sh tools/release.sh

# Source archive of what is checked in (git archive), with its .sha256.
dist:
	git archive --format=tar --prefix=midiero-$(VERSION)/ HEAD | gzip -9 > midiero-$(VERSION)-src.tar.gz
	$(SHA256SUM) midiero-$(VERSION)-src.tar.gz > midiero-$(VERSION)-src.tar.gz.sha256
	@cat midiero-$(VERSION)-src.tar.gz.sha256

