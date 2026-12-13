PREFIX ?= $(HOME)/.local

.PHONY: all image video install clean

all: image video

image:
	$(MAKE) -C image all

video:
	$(MAKE) -C video all

install:
	$(MAKE) -C image install PREFIX=$(PREFIX)
	$(MAKE) -C video install PREFIX=$(PREFIX)

clean:
	$(MAKE) -C image clean
	$(MAKE) -C video clean
