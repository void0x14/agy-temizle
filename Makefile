CC = gcc
CFLAGS = -O2 -Wall -Wextra -Wno-format-truncation -std=c11 $(shell pkg-config --cflags gtk4 sqlite3)
LDFLAGS = -s $(shell pkg-config --libs gtk4 sqlite3)

agy-temizle: main.c core.c proto.c agy.h
	$(CC) $(CFLAGS) -o $@ main.c core.c proto.c $(LDFLAGS)

clean:
	rm -f agy-temizle
