CC      ?= cc
CFLAGS  ?= -O2 -s -std=c11 -Wall -Wextra

# ---------- default: shipping binary (fully static, minimal) ----------
hch: hch.c win32/compat.c win32/portfs.c vendor/done gui_html.h
	$(CC) $(CFLAGS) -static-libgcc -o hch hch.c win32/compat.c win32/portfs.c \
		-Ivendor/curl-install/include vendor/curl-install/lib/libcurl.a \
		$$( . ./vendor/done 2>/dev/null; echo "-I$${SSL_PREFIX:-/usr}/include -I$${SSL_PREFIX:-/usr}/include/x86_64-linux-gnu $${SSL_PREFIX:-/usr}/lib/x86_64-linux-gnu/libssl.a $${SSL_PREFIX:-/usr}/lib/x86_64-linux-gnu/libcrypto.a" ) \
		/usr/lib/x86_64-linux-gnu/libz.a /usr/lib/x86_64-linux-gnu/libzstd.a -lpthread -ldl -lm
	@printf 'built ./hch (static, %s KB)\n' "$$(( $$(stat -c%s hch) / 1024 ))"

gui_html.h: gui.html
	@{ echo 'static const char GUI_HTML[] ='; \
	   sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/' gui.html; \
	   echo ';'; } > gui_html.h
	@printf 'gen gui_html.h (%s KB)\n' "$$(( $$(stat -c%s gui_html.h) / 1024 ))"

# ---------- fast dev build (dynamic libcurl, for hacking) ----------
dynamic: hch.c gui_html.h
	$(CC) $(CFLAGS) -o hch hch.c win32/compat.c win32/portfs.c -lcurl -lpthread -lm
	@printf 'built ./hch (dynamic, %s KB)\n' "$$(( $$(stat -c%s hch) / 1024 ))"

# ---------- native Windows build (mingw-w64 / zig cc — see docs/BUILD-WINDOWS.md) ----------
# Needs, once:  sh win32/fetch_pieces.sh            # musl regex (mingw has no <regex.h>)
#               a libcurl for Windows (MSYS2: pacman -S mingw-w64-ucrt-x86_64-curl)
WIN_CC     ?= x86_64-w64-mingw32-gcc
WIN_CURL   ?= vendor-win/curl-install
WIN_CFLAGS ?= -O2 -s -std=c11 -Wall -Wextra -D_WIN32 -Iwin32 -Iwin32/musl-regex
WIN_LIBS   ?= -L$(WIN_CURL)/lib -lcurl -lws2_32 -lbcrypt -lcrypt32 -lm
windows: hch.c win32/compat.c win32/portfs.c $(wildcard win32/musl-regex/regcomp.c win32/musl-regex/regexec.c)
	@test -f win32/musl-regex/regcomp.c || { echo "run first:  sh win32/fetch_pieces.sh"; exit 1; }
	$(WIN_CC) $(WIN_CFLAGS) -I$(WIN_CURL)/include -o hch.exe \
		hch.c win32/compat.c win32/portfs.c win32/musl-regex/regcomp.c win32/musl-regex/regexec.c \
		$(WIN_LIBS)
	@printf 'built ./hch.exe (%s KB)\n' "$$(( $$(stat -c%s hch.exe) / 1024 ))"

vendor/done:
	sh vendor.sh

test: hch
	./hch --selftest

bench: hch
	@echo "binary: $$(stat -c%s hch) bytes"
	@t0=$$(date +%s%N); for i in $$(seq 200); do ./hch --version >/dev/null; done; \
	 t1=$$(date +%s%N); echo "startup: $$(( (t1-t0)/2000000 )) ms total, $$(( (t1-t0)/200000000 )).$$(( ((t1-t0)/20000000) % 10 )) ms/run (200 runs)"
	@printf '/status\n/quit\n' | ./hch 2>/dev/null | grep memory

install: hch
	install -Dm755 hch $(DESTDIR)$(PREFIX)/bin/hch

clean:
	rm -f hch

distclean: clean
	rm -rf vendor

PREFIX ?= /usr/local
.PHONY: dynamic test bench install clean distclean
