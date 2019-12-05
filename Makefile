CC = clang
CFLAGS = -Wall -O2
FRAMEWORKS = -framework CoreFoundation -framework IOKit
TARGET = usbwatch
PREFIX = /usr/local

.PHONY: all clean install uninstall

all: $(TARGET)

$(TARGET): usbwatch.c
	$(CC) $(CFLAGS) -o $@ $< $(FRAMEWORKS)

install: $(TARGET)
	install -m 755 $(TARGET) $(PREFIX)/bin/

uninstall:
	rm -f $(PREFIX)/bin/$(TARGET)

clean:
	rm -f $(TARGET)
