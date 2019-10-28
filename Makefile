CC = clang
CFLAGS = -Wall -O2
FRAMEWORKS = -framework CoreFoundation -framework IOKit
TARGET = usbwatch
PREFIX = /usr/local

.PHONY: all clean install

all: $(TARGET)

$(TARGET): usbwatch.c
	$(CC) $(CFLAGS) -o $@ $< $(FRAMEWORKS)

install: $(TARGET)
	install -m 755 $(TARGET) $(PREFIX)/bin/

clean:
	rm -f $(TARGET)
