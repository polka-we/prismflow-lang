CC ?= cc
CFLAGS ?= -O2 -std=c99 -Wall -Wextra
all: prism prismcheck
src/prism.c: $(wildcard src/parts/*.c)
	./tools/amalgamate.sh
prism: src/prism.c src/main.c include/prism.h
	$(CC) $(CFLAGS) -Iinclude src/prism.c src/main.c -o prism -lm -lpthread
	cp prism prismflow
prismcheck: src/prism.c src/check_main.c include/prism.h
	$(CC) $(CFLAGS) -Iinclude src/prism.c src/check_main.c -o prismcheck -lm -lpthread
PREFIX ?= /usr/local
install: prism prismcheck
	mkdir -p $(DESTDIR)$(PREFIX)/bin
	cp prism $(DESTDIR)$(PREFIX)/bin/prismflow
	cp prismcheck $(DESTDIR)$(PREFIX)/bin/prismcheck
uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/prismflow $(DESTDIR)$(PREFIX)/bin/prismcheck
test: prism
	./tests/run.sh
clean:
	rm -f prism prismflow prismcheck
.PHONY: all test clean install uninstall
