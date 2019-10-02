CC = clang
CFLAGS = -Wall -O2
FRAMEWORKS = -framework CoreFoundation -framework IOKit
TARGET = usbwatch
PREFIX = /usr/local

all: $(TARGET)

$(TARGET): usbwatch.c
	$(CC) $(CFLAGS) -o $@ $< $(FRAMEWORKS)

install: $(TARGET)
	install -m 755 $(TARGET) $(PREFIX)/bin/

clean:
	rm -f $(TARGET)
