PREFIX  ?= $(HOME)/.local
CC      ?= cc
LTO     := $(shell echo 'int main(void){return 0;}' > .lto.c; $(CC) -flto=auto .lto.c -o .lto 2>/dev/null && echo -flto=auto; rm -f .lto .lto.c)
CFLAGS  ?= -O2 $(LTO)
STD      = -std=gnu11
WARN     = -Wall -Wextra
SRC      = $(wildcard src/*.c)
OBJ      = $(SRC:src/%.c=build/%.o)
PCRE    := $(shell pkg-config --cflags --libs libpcre2-8 2>/dev/null || echo -lpcre2-8)

hyprcode: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,-O1,--as-needed,-z,relro -s -o $@ $^ $(PCRE) -pthread -ldl

build/%.o: src/%.c src/hc.h Makefile
	@mkdir -p build
	$(CC) $(STD) $(CFLAGS) $(WARN) -pthread -c -o $@ $<

# address and undefined-behaviour sanitizers, used by the tests
debug: $(SRC) src/hc.h
	@mkdir -p build
	$(CC) $(STD) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(WARN) -o build/hyprcode-debug $(SRC) $(PCRE) -pthread -ldl

test: debug
	python3 tests/run.py build/hyprcode-debug

install: hyprcode
	install -Dm755 hyprcode $(DESTDIR)$(PREFIX)/bin/hyprcode
	ln -sf hyprcode $(DESTDIR)$(PREFIX)/bin/hc
	install -Dm644 hyprcode.desktop $(DESTDIR)$(PREFIX)/share/applications/hyprcode.desktop

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/hyprcode $(DESTDIR)$(PREFIX)/bin/hc $(DESTDIR)$(PREFIX)/share/applications/hyprcode.desktop

clean:
	rm -rf build hyprcode

.PHONY: debug test install uninstall clean
