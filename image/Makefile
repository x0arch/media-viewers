CC ?= cc
CXX ?= c++
PREFIX ?= $(HOME)/.local
TARGET := image
SOURCES := src/image.c src/image-svg.c ../common/viewer-ui.c
HEADERS := $(filter-out src/image-svg.c,$(wildcard src/image-*.c)) src/image-metadata.h src/image-svg.h \
          ../common/viewer-ui.h ../common/viewer-input.c
METADATA_OBJECT := build/image-metadata.o

USE_RESVG ?= $(shell pkg-config --exists resvg && echo 1 || echo 0)
ifeq ($(USE_RESVG),1)
SVG_PKG := resvg
SVG_DEF := -DHAVE_RESVG=1
else
SVG_PKG := librsvg-2.0
SVG_DEF := -DHAVE_LIBRSVG=1
endif

PKGS := gtk4 gdk-pixbuf-2.0 exiv2 $(SVG_PKG)

CPPFLAGS += -I../common $(SVG_DEF) $(shell pkg-config --cflags $(PKGS))
CFLAGS ?= -O2 -fdata-sections -ffunction-sections
CFLAGS += -std=c17 -flto=auto -Wall -Wextra -Wpedantic -Wno-deprecated-declarations
LDFLAGS += -Wl,-O2 -Wl,--as-needed -Wl,--gc-sections -flto=auto
LDLIBS += $(shell pkg-config --libs $(PKGS)) -lm -lstdc++

.PHONY: all install clean debug

all: $(TARGET)

$(METADATA_OBJECT): src/image-metadata.cpp src/image-metadata.h Makefile
	mkdir -p build
	$(CXX) $(CPPFLAGS) -O2 -std=c++17 -Wall -Wextra -c $< -o $@

$(TARGET): $(SOURCES) $(HEADERS) $(METADATA_OBJECT) Makefile
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(SOURCES) $(METADATA_OBJECT) -o $@ $(LDLIBS)
	strip $@

install: $(TARGET)
	install -Dm755 $(TARGET) $(DESTDIR)$(PREFIX)/bin/$(TARGET)
	install -Dm644 ../packaging/io.github.x0arch.Image.desktop $(DESTDIR)$(PREFIX)/share/applications/io.github.x0arch.Image.desktop

debug: CFLAGS := -O0 -g3 -std=c17 -Wall -Wextra -Wpedantic -Wno-deprecated-declarations
debug: clean $(TARGET)

clean:
	rm -f $(TARGET) $(METADATA_OBJECT)
	rmdir build 2>/dev/null || true
