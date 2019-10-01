CC = clang
CFLAGS = -Wall -O2
FRAMEWORKS = -framework CoreFoundation -framework IOKit
TARGET = usbwatch

all: $(TARGET)

$(TARGET): usbwatch.c
	$(CC) $(CFLAGS) -o $@ $< $(FRAMEWORKS)

clean:
	rm -f $(TARGET)
