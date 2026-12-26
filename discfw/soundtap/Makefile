# The sound copy for moving themes. For the Disc: make CROSS=/opt/mipsel-n2008-musl-cross/bin/mipsel-linux-musl-
# No C library is linked in or asked for: whichever one the player uses is there already.
CC := $(CROSS)gcc
CFLAGS := -O2 -std=gnu11 -Wall -Wextra -ffreestanding -fno-stack-protector -fvisibility=hidden

libdisco-soundtap.so: soundtap.c
	$(CC) $(CFLAGS) -fPIC -shared -nostdlib -Wl,-z,noexecstack -Wl,--hash-style=sysv -Wl,-s -o $@ $< $(shell $(CC) -print-libgcc-file-name)

clean:
	rm -f libdisco-soundtap.so
.PHONY: clean
