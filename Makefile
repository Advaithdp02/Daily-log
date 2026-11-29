CC = gcc

CFLAGS = -Wall -Wextra -Iinclude -Isrc

# libcjson installs its header under <cjson/cJSON.h>; use pkg-config when
# available and fall back to the usual -lcjson link flag otherwise.
CJSON_LIBS := $(shell pkg-config --libs libcjson 2>/dev/null || echo -lcjson)
LIBS = -lcurl -lcrypto $(CJSON_LIBS)

SRC = src/main.c src/auth.c src/config.c src/sheets.c

TARGET = dailylog

.PHONY: all clean install auth

all: $(TARGET)

$(TARGET): $(SRC) include/auth.h include/config.h include/sheets.h
	$(CC) $(CFLAGS) $(SRC) -o $(TARGET) $(LIBS)

auth: $(TARGET)
	./$(TARGET) auth

clean:
	rm -f $(TARGET)

install: $(TARGET)
	mkdir -p ~/.local/bin
	cp $(TARGET) ~/.local/bin/
