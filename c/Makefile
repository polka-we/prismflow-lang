CC ?= cc
CFLAGS ?= -O2 -std=c99 -Wall -Wextra
LDDL ?= -ldl
all: prism prismcheck
src/prism.c: $(wildcard src/parts/*.c)
	./tools/amalgamate.sh
prism: src/prism.c src/main.c include/prism.h
	$(CC) $(CFLAGS) -Iinclude src/prism.c src/main.c -o prism -lm -lpthread $(LDDL)
	cp prism prismflow
prismcheck: src/prism.c src/check_main.c include/prism.h
	$(CC) $(CFLAGS) -Iinclude src/prism.c src/check_main.c -o prismcheck -lm -lpthread $(LDDL)
test: prism
	./tests/run.sh
clean:
	rm -f prism prismflow prismcheck
.PHONY: all test clean
