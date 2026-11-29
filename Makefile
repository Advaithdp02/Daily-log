CC = gcc

CURL_CFLAGS := $(shell pkg-config --cflags libcurl 2>/dev/null)
CURL_LIBS := $(shell pkg-config --libs libcurl 2>/dev/null || echo -lcurl)
SSL_CFLAGS := $(shell pkg-config --cflags openssl 2>/dev/null)
SSL_LIBS := $(shell pkg-config --libs openssl 2>/dev/null || echo -lcrypto)
CJSON_CFLAGS := $(shell pkg-config --cflags libcjson 2>/dev/null)
CJSON_LIBS := $(shell pkg-config --libs libcjson 2>/dev/null || echo -lcjson)

CFLAGS = -Wall -Wextra -Iinclude -Isrc $(CURL_CFLAGS) $(SSL_CFLAGS) $(CJSON_CFLAGS)
LIBS = $(CURL_LIBS) $(SSL_LIBS) $(CJSON_LIBS)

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
