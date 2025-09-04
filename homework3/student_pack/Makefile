CC = g++
CFLAGS = -Wall -g -std=c++11
OBJECTS = main.o ext2fs_print.o

all: histext2fs

histext2fs: $(OBJECTS)
	$(CC) $(OBJECTS) -o histext2fs

main.o: main.cpp ext2fs.h ext2fs_print.h
	$(CC) $(CFLAGS) -c main.cpp

ext2fs_print.o: ext2fs_print.c ext2fs.h ext2fs_print.h
	$(CC) $(CFLAGS) -c ext2fs_print.c

clean:
	rm -f *.o histext2fs