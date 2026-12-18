# Twenty20.  Targets 68020-68060 (Falcon, TT, Raven, ARAnyM).
#   make                 the Atari builds: build/twenty20.app and build/t20cli.ttp
#   make host            t20cli for the build machine (Linux), for the tests
#   make test            host build, then tests/run.sh
#   make CROSS=m68k-atari-mint-   with an older a.out toolchain
CROSS   ?= m68k-atari-mintelf-
CC      := $(CROSS)gcc
STRIP   := $(CROSS)strip
CFLAGS  ?= -O2 -m68020-60 -Wall -Wextra -fomit-frame-pointer
HOSTCC  ?= gcc
HOSTCFLAGS ?= -O2 -g -Wall -Wextra

B := build

APP_SRC := src/twenty20.c
CLI_SRC := tools/t20cli.c
HDRS    := $(wildcard src/*.h)

all: $(B)/twenty20.app $(B)/t20cli.ttp

$(B):
	mkdir -p $(B)

$(B)/twenty20.app: $(APP_SRC) $(HDRS) | $(B)
	$(CC) $(CFLAGS) -o $@ $(APP_SRC) -lgem
	$(STRIP) $@

$(B)/t20cli.ttp: $(CLI_SRC) $(HDRS) | $(B)
	$(CC) $(CFLAGS) -o $@ $(CLI_SRC)
	$(STRIP) $@

host: $(B)/t20cli

$(B)/t20cli: $(CLI_SRC) $(HDRS) | $(B)
	$(HOSTCC) $(HOSTCFLAGS) -o $@ $(CLI_SRC)

test: host
	sh tests/run.sh $(B)/t20cli

clean:
	rm -rf $(B)

.PHONY: all host test clean
