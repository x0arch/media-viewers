CC ?= cc
CFLAGS ?= -O2 -pipe -fdata-sections -ffunction-sections -flto=auto
PKGS := gtk4 gstreamer-1.0 gstreamer-base-1.0 gstreamer-controller-1.0
PREFIX ?= $(HOME)/.local
CPPFLAGS += -DVIDEO_LIBEXECDIR=\"$(PREFIX)/libexec\"
CFLAGS += -std=c17 -Wall -Wextra -Wpedantic -I../common $(shell pkg-config --cflags $(PKGS))
LDLIBS += $(shell pkg-config --libs $(PKGS)) -lm -Wl,-O2 -Wl,--as-needed -Wl,--gc-sections -flto=auto

TARGET = video
SOURCES = video.c ../common/viewer-ui.c
HEADERS = src/video-frame-copy.c ../common/viewer-ui.h ../common/viewer-input.c src/video-trim.c src/video-crop.c src/video-encode.c src/video-feedback.c src/video-thumbnails.c src/video-output.c src/video-rate.c src/video-resume.c src/video-step.c src/video-export-job.c src/video-audio.c

.PHONY: all install clean

all: $(TARGET)

$(TARGET): $(SOURCES) $(HEADERS) Makefile
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SOURCES) -o $@ $(LDLIBS)
	strip $@

install: $(TARGET)
	install -Dm755 $(TARGET) $(DESTDIR)$(PREFIX)/bin/$(TARGET)
	install -Dm755 tools/video-audio.py $(DESTDIR)$(PREFIX)/libexec/video-audio
	install -Dm644 ../packaging/io.github.x0arch.Video.desktop $(DESTDIR)$(PREFIX)/share/applications/io.github.x0arch.Video.desktop

clean:
	rm -f $(TARGET)
