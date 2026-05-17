CC = gcc
CFLAGS = -Wall -Wextra -O0 -g -fno-omit-frame-pointer -no-pie

all: task11_var1

task11_var1: task11_var1.c
	$(CC) $(CFLAGS) task11_var1.c -o task11_var1

clean:
	rm -f task11_var1 crash.log .run_count

.PHONY: all clean
