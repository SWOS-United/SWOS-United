# fork.mk -- SWOS United's own build additions. OpenSWOS's Makefile -include's this file
# (docs/FORKING.md), so SWOS United never edits the Makefile itself.
#
# A Raspberry Pi's 32-bit build cross-made from a PC (make ARM=1 NETPLAY=1, scripts/build_dist.sh):
# GGPO-X is C++, and the Makefile names no armhf C++ compiler (ARM64's it does) -- the host's g++
# would build x86 objects into it. Its LINK was taken from CXX before this file is read: both here.
ifdef ARM
ifeq ($(NETPLAY),1)
ifeq (,$(filter arm% aarch64,$(shell uname -m)))
CXX  := arm-linux-gnueabihf-g++
LINK := $(CXX)
endif
endif
endif

# mbedTLS (third_party/mbedtls, 3.6.2 -- Apache-2.0 OR GPL-2.0-or-later): HTTPS to
# sensiblesoccer.de -- the account log-in, the rankings, the leagues and the match results
# (third_party/swos-api/client/src/https_client.c). Every netplay build: the web build makes its
# requests with the browser's fetch (https_client_web.c) and needs mbedTLS only for SHA-256 (the
# remembered password's mask, a world package's check) -- what it does not call is not linked.
ifeq ($(NETPLAY),1)
MBEDTLS_DIR  := third_party/mbedtls
MBEDTLS_SRCS := $(wildcard $(MBEDTLS_DIR)/library/*.c)
MBEDTLS_OBJS := $(patsubst $(MBEDTLS_DIR)/library/%.c,$(OBJDIR)/mbedtls/%.o,$(MBEDTLS_SRCS))
OBJECTS      += $(MBEDTLS_OBJS)
DEPS         += $(MBEDTLS_OBJS:.o=.d)
CFLAGS       += -I$(MBEDTLS_DIR)/include -DSWOS_HTTPS=1
# The Mac's update checks the new app's signature as Gatekeeper does (src/united_update.c).
ifeq ($(UNAME_S),Darwin)
LDLIBS       += -framework Security -framework CoreFoundation
endif
# -w: third-party code, compiled as upstream ships it.
FORK_CFLAGS  := $(ARCHFLAGS) -O2 -g -MMD -MP -w -I$(MBEDTLS_DIR)/include -I$(MBEDTLS_DIR)/library

# ($(OBJDIR)/.build-flags: the Makefile's BUILD_FLAGS_STAMP, not defined yet where this is read)
$(OBJDIR)/mbedtls/%.o: $(MBEDTLS_DIR)/library/%.c $(OBJDIR)/.build-flags
	@mkdir -p $(dir $@)
	$(CC) $(FORK_CFLAGS) -c $< -o $@
endif

# SWOS-API's client (third_party/swos-api/client, a submodule): SWOS United's online API, the
# game's side -- the sites' addresses and answers, the log-in and its session, the HTTPS
# transport, the challenges' and speedruns' records (SWOS-API's client/README.md). Every SDL
# build: the screens read its JSON / XML helpers even without HTTPS (its files guard what needs
# it). New API code goes THERE, never in src/ (.claude/UNITED.md).
SWOSAPI_DIR  := third_party/swos-api/client
SWOSAPI_SRCS := $(wildcard $(SWOSAPI_DIR)/src/*.c)
ifeq ($(SWOSAPI_SRCS),)
$(error $(SWOSAPI_DIR) is empty: git submodule update --init third_party/swos-api)
endif
SWOSAPI_OBJS := $(patsubst $(SWOSAPI_DIR)/src/%.c,$(OBJDIR)/swos-api/%.o,$(SWOSAPI_SRCS))
OBJECTS      += $(SWOSAPI_OBJS)
DEPS         += $(SWOSAPI_OBJS:.o=.d)
CFLAGS       += -I$(SWOSAPI_DIR)/include

$(OBJDIR)/swos-api/%.o: $(SWOSAPI_DIR)/src/%.c $(OBJDIR)/.build-flags
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# The LZMA SDK's 7z decoder (third_party/lzma, public domain): SWOS 2020's shared custom challenges
# are 7z archives (.SCN; src/united_scn.c). Every SDL build.
LZMA_DIR  := third_party/lzma
LZMA_SRCS := $(wildcard $(LZMA_DIR)/*.c)
LZMA_OBJS := $(patsubst $(LZMA_DIR)/%.c,$(OBJDIR)/lzma/%.o,$(LZMA_SRCS))
OBJECTS   += $(LZMA_OBJS)
DEPS      += $(LZMA_OBJS:.o=.d)
CFLAGS    += -I$(LZMA_DIR)

$(OBJDIR)/lzma/%.o: $(LZMA_DIR)/%.c $(OBJDIR)/.build-flags
	@mkdir -p $(dir $@)
	$(CC) $(ARCHFLAGS) -O2 -g -MMD -MP -w -c $< -o $@

# The web's start-up sound (src/platform_sdl.c Platform_LoadingYield): every fopen goes through
# __wrap_fopen, which lets the browser play the music while the game loads (one thread there).
# SWOS_FOPEN_WRAP=1 builds it natively as well (it then only counts, for a test).
ifneq ($(WASM)$(SWOS_FOPEN_WRAP),)
CFLAGS  += -DSWOS_FOPEN_WRAP=1
LDFLAGS += -Wl,--wrap=fopen
ifndef WASM
LDFLAGS += -Wl,--wrap=fopen64
endif
endif
