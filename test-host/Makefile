# Host test harness: builds the native stack for x86_64 Linux with
# AddressSanitizer + UBSan and runs it against an emulated USB disk.
NTFS := ../ntfs-3g
CPP  := ..

SAN    ?= -fsanitize=address,undefined -fno-omit-frame-pointer
INC    := -DHAVE_CONFIG_H -I$(NTFS) -I$(NTFS)/include/ntfs-3g -I$(CPP) -I.
CFLAGS := -g -O1 $(SAN) $(INC) -Wall -Wno-address-of-packed-member

LIBSRC := $(wildcard $(NTFS)/libntfs-3g/*.c)
LIBOBJ := $(patsubst $(NTFS)/libntfs-3g/%.c,objs/%.o,$(LIBSRC))
OURSRC := $(CPP)/usb_bot.c $(CPP)/usb_uas.c $(CPP)/trace.c $(CPP)/blockdev.c $(CPP)/partition.c $(CPP)/ntfs_bridge.c mock_usb.c

all: test_main test_blockdev engine_host

objs/%.o: $(NTFS)/libntfs-3g/%.c
	@mkdir -p objs
	$(CC) $(CFLAGS) -w -c -o $@ $<

lib.a: $(LIBOBJ)
	ar rcs $@ $^

test_main: test_main.c $(OURSRC) lib.a
	$(CC) $(CFLAGS) -o $@ test_main.c $(OURSRC) lib.a

test_blockdev: test_blockdev.c $(OURSRC) lib.a
	$(CC) $(CFLAGS) -o $@ test_blockdev.c $(OURSRC) lib.a

# The engine program, with the emulated disk (OP_OPEN_MOCK) and sanitizers;
# test_engine_fd.py (and the app's own client tests) talk to it over a Unix
# socket.
engine_host: $(CPP)/engine.c $(OURSRC) lib.a
	$(CC) $(CFLAGS) -DNB_HOST_TEST -o $@ $(CPP)/engine.c $(OURSRC) lib.a -lpthread

clean:
	rm -rf objs lib.a test_main test_blockdev engine_host out

.PHONY: all clean
