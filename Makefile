# Native installer for offline PS5 WebKit shortcut apps.
PYTHON := python3
LOADER ?= $(if $(wildcard third_party/ps5-webkit-remote-loader/installer/common/common.mk),third_party/ps5-webkit-remote-loader,../..)
INSTALLER_COMMON := $(LOADER)/installer/common
include $(INSTALLER_COMMON)/common.mk
SDK ?= $(or $(PS5_PAYLOAD_SDK),/opt/ps5-payload-sdk)
CC := $(SDK)/bin/prospero-clang
STRIP := $(SDK)/bin/prospero-strip
TARGET := $(SDK)/target
CFLAGS := -Os -Wall -ffunction-sections -fdata-sections -Iinclude -I$(INSTALLER_COMMON) -I$(TARGET)/include
LDFLAGS := -Wl,--gc-sections
LIBS := $(TARGET)/lib/libmicrohttpd.a -L$(TARGET)/lib -lpthread \
        -lSceNetCtl -lSceUserService -lSceSystemService -lSceAppInstUtil
# The shared installer helper follows symlinks while clearing WebKit data;
# use the hardened product-specific cleaner instead.
COMMON_SRCS := $(filter-out $(INSTALLER_COMMON)/webkit_cleaner.c,$(INSTALLER_COMMON_SRCS))
SRCS := src/main.c src/http_server.c src/http_policy.c src/webkit_cleaner.c src/browser_close.c src/proc_find.c src/app_suppress.c $(COMMON_SRCS)
ELF := installer.elf
STORE_ELF := store.elf

# Active build profile (profiles/<name>.json or path to a JSON profile).
PROFILE ?= nano-store
export PROFILE
PROFILE_HEADER := include/wkali_profile.h
PROFILE_MK := build/profile.mk

ifneq ($(filter-out clean store manager,$(MAKECMDGOALS))$(if $(MAKECMDGOALS),,all),)
_PROFILE_OK := $(shell $(PYTHON) tools/profile_config.py --sync-header --write-mk $(PROFILE_MK) && echo ok)
ifneq ($(_PROFILE_OK),ok)
$(error Invalid or unknown PROFILE '$(PROFILE)'. Check profiles/*.json)
endif
include $(PROFILE_MK)
else
_PROFILE_OK := $(shell $(PYTHON) tools/profile_config.py --write-mk $(PROFILE_MK) 2>/dev/null && echo ok)
ifeq ($(_PROFILE_OK),ok)
include $(PROFILE_MK)
endif
endif

# One version per make invocation, including dirty-tree builds.
ifndef BUILD_VERSION
BUILD_VERSION := $(shell $(PYTHON) tools/gen_version.py --print)
endif
export BUILD_VERSION

APP_PAGE := build/autoloader/index.html
STAGE := frontend/dist
REGISTRY := include/file_registry.h include/file_registry.c
ICONS := assets/icon0.png

# Optional cache-repair hardware test builds; use make clean all when changing.
SIMULATE ?= 0
ifneq ($(SIMULATE),0)
CFLAGS += -DINSTALLER_SIMULATE_CACHE_CORRUPTION=$(SIMULATE)
endif

SQLITE_DIR := build/deps/sqlite
SQLITE_C := $(SQLITE_DIR)/sqlite3.c
SQLITE_H := $(SQLITE_DIR)/sqlite3.h
SQLITE_OBJ := build/sqlite3.o
CFLAGS += -I$(SQLITE_DIR)
EXTRA_ELF_OBJS := $(SQLITE_OBJ)
ifeq ($(PROFILE_HOME_PLACEMENT),1)
SRCS += src/home_placement.c
endif

all: $(ELF)

profile:
	$(PYTHON) tools/profile_config.py --sync-header --json

version:
	$(PYTHON) tools/gen_version.py

version-header:
	$(PYTHON) tools/gen_version.py --header-only

print-version:
	@echo $(BUILD_VERSION)

test:
	$(PYTHON) tools/test_profiles.py
	$(PYTHON) tools/test_modular_build.py
	$(PYTHON) tools/test_http_policy.py
	$(PYTHON) tools/test_webkit_cleaner.py
	$(PYTHON) tools/test_browser_close.py
	$(PYTHON) tools/test_app_suppress.py
	$(PYTHON) tools/test_combo_runner.py
	$(PYTHON) tools/test_shellcore_guard.py
	$(PYTHON) tools/test_shellui_hide.py
	$(PYTHON) tools/test_home_placement.py
	$(PYTHON) tools/test_manifest.py
	$(PYTHON) tools/test_store.py
	node tools/test_installer.js
	node tools/test_selection_flow.js

# Run on Linux or in the SDK container; PS5 services are stubbed.
test-native:
	$(PYTHON) $(LOADER)/tools/installer_common_test.py

icons: $(ICONS)
assets/icon0.png: $(PROFILE_ICON) $(PROFILE_HEADER) tools/gen_icons.py
	$(PYTHON) tools/gen_icons.py

payload-deps:
	./tools/download_deps.sh

ifeq ($(PROFILE_ID),nano-store)
$(PAYLOAD_DEPS_STAMP): $(STORE_ELF) $(PROFILE_FILE) tools/download_deps.sh
	@mkdir -p $(dir $@) $(dir $(PAYLOAD_BIN))
	cp $(STORE_ELF) $(PAYLOAD_BIN)
	./tools/download_deps.sh
	@touch $@
else
$(PAYLOAD_DEPS_STAMP): $(PROFILE_FILE) tools/download_deps.sh
	@mkdir -p $(dir $@)
	./tools/download_deps.sh
	@touch $@
endif

$(PAYLOAD_BINS): $(PAYLOAD_DEPS_STAMP)
	@test -s $@ || ./tools/download_deps.sh
	@test -s $@

$(PAYLOAD_LAUNCHER): $(PAYLOAD_BINS) $(PROFILE_FILE) $(PROFILE_HEADER) $(INSTALLER_COMMON)/inflate.c $(INSTALLER_COMMON)/inflate.h launcher/bootstrap.c launcher/runner.c launcher/runner_plan.c include/runner_plan.h launcher/shellcore_guard.c include/shellcore_guard.h launcher/shellui_hide.c launcher/shellui_hide_hooks.c launcher/shellui_hide_boot.S launcher/shellui_hide.ld include/shellui_hide.h include/shellui_hide_shared.h src/app_suppress.c include/app_suppress.h src/browser_close.c include/browser_close.h src/proc_find.c include/proc_find.h tools/build_launcher.sh $(wildcard third_party/ps5-elfldr/*.c third_party/ps5-elfldr/*.h)
	./tools/build_launcher.sh

# Homescreen page: the profile's payload is embedded in the one-shot launcher,
# so there is no target payload socket and no runtime listener.
page: $(PAYLOAD_LAUNCHER) $(PROFILE_HEADER)
	@mkdir -p build/autoloader
	$(PYTHON) tools/build_modular_page.py \
	    --output-dir build/autoloader \
	    --loader-dir $(LOADER) \
	    --version $(BUILD_VERSION) \
	    --elfldr-name $(PAYLOAD_LAUNCHER_NAME) \
	    --elfldr-bin $(PAYLOAD_LAUNCHER)

registry: version page
	rm -rf $(STAGE)
	@mkdir -p $(STAGE)/app/$(BUILD_VERSION)
	cp frontend/installer-page/index.html $(STAGE)/
	cp frontend/pointer/index.html $(STAGE)/app/index.html
	cp -R build/autoloader/. $(STAGE)/app/$(BUILD_VERSION)/
	$(PYTHON) tools/gen_file_registry.py $(STAGE) $(word 1,$(REGISTRY)) $(word 2,$(REGISTRY))

$(SQLITE_C): tools/download_sqlite.sh
	./tools/download_sqlite.sh
	@test -s $(SQLITE_C) && test -s $(SQLITE_H)

$(SQLITE_H): $(SQLITE_C)
	@test -s $@ || ./tools/download_sqlite.sh
	@test -s $@

$(SQLITE_OBJ): $(SQLITE_C) $(SQLITE_H)
	@mkdir -p $(dir $@)
	$(CC) -Os -ffunction-sections -fdata-sections -I$(SQLITE_DIR) \
	    -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION=1 -DSQLITE_ENABLE_JSON1=1 \
	    -c $(SQLITE_C) -o $@

$(ELF): registry icons $(EXTRA_ELF_OBJS) $(SRCS) $(wildcard include/*.h) $(wildcard src/*.h) $(INSTALLER_COMMON_HEADERS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(SRCS) include/file_registry.c $(EXTRA_ELF_OBJS) $(LIBS)
	$(STRIP) $@

# Online App Store / Installer / Updater ELF (nano-store_v*.elf).
STORE_BUILD := build/store
STORE_HTML_H := $(STORE_BUILD)/assets_index_html.h
STORE_CA_H := $(STORE_BUILD)/assets_cacert_pem.h
STORE_FS_ELF := build/deps/browser-fullscreen/web-browser-fullscreen-v0.1b.elf
STORE_FS_H := $(STORE_BUILD)/assets_browser_fullscreen.h
STORE_CA_BUNDLE ?= $(TARGET)/etc/ca-bundle.crt
STORE_STUB_CC := $(if $(wildcard $(SDK)/bin/clang),$(SDK)/bin/clang,clang)
STORE_STUB_LD := $(if $(wildcard $(SDK)/bin/ld.lld),$(SDK)/bin/ld.lld,ld.lld)
STORE_STUB_CFLAGS := --target=x86_64-sie-ps5 -ffreestanding -fPIC -fvisibility=hidden -Os -Wall -Werror \
	-fno-stack-protector -fno-jump-tables -fno-builtin \
	-fno-asynchronous-unwind-tables -Iinclude
STORE_STUB_BOOT_O := $(STORE_BUILD)/shellui_hide_boot.o
STORE_STUB_HOOKS_O := $(STORE_BUILD)/shellui_hide_hooks.o
STORE_STUB_BIN := $(STORE_BUILD)/shellui_hide_stub.bin
STORE_SRCS := \
	store/main.c \
	store/http_server.c \
	store/manifest_parse.c \
	store/installed_scan.c \
	store/sha256.c \
	store/net_client.c \
	store/dns_fallback.c \
	store/dns_fallback_ps5.c \
	store/ps5_exec.c \
	store/zip_extract.c \
	src/browser_close.c \
	src/proc_find.c \
	src/home_placement.c \
	launcher/shellui_hide.c \
	$(INSTALLER_COMMON)/inflate.c \
	$(INSTALLER_COMMON)/ps5_launcher.c \
	$(INSTALLER_COMMON)/log.c \
	$(INSTALLER_COMMON)/notification.c \
	third_party/ps5-elfldr/elfldr.c \
	third_party/ps5-elfldr/pt.c \
	third_party/ps5-elfldr/notify.c
STORE_CFLAGS := -Os -Wall -Wframe-larger-than=12288 -ffunction-sections -fdata-sections \
	-Istore -I$(STORE_BUILD) -Wa,-I$(STORE_BUILD) -Iinclude -I$(SQLITE_DIR) \
	-I$(INSTALLER_COMMON) -Ithird_party/ps5-elfldr -I$(TARGET)/include
STORE_LDFLAGS := -Wl,--gc-sections -Wl,--wrap=getaddrinfo
STORE_LIBS := \
	$(TARGET)/lib/libcurl.a \
	$(TARGET)/lib/libmbedtls.a \
	$(TARGET)/lib/libmbedx509.a \
	$(TARGET)/lib/libmbedcrypto.a \
	$(TARGET)/lib/libmicrohttpd.a \
	-L$(TARGET)/lib -lpthread \
	-lSceNetCtl -lSceUserService -lSceSystemService \
	-lSceHttp2 -lSceSsl -lSceNet

$(STORE_STUB_BOOT_O): launcher/shellui_hide_boot.S include/shellui_hide_shared.h
	@mkdir -p $(STORE_BUILD)
	$(STORE_STUB_CC) $(STORE_STUB_CFLAGS) -c -o $@ $<

$(STORE_STUB_HOOKS_O): launcher/shellui_hide_hooks.c include/shellui_hide_shared.h
	@mkdir -p $(STORE_BUILD)
	$(STORE_STUB_CC) $(STORE_STUB_CFLAGS) -c -o $@ $<

$(STORE_STUB_BIN): $(STORE_STUB_BOOT_O) $(STORE_STUB_HOOKS_O) launcher/shellui_hide.ld
	$(STORE_STUB_LD) --no-relax --oformat=binary -T launcher/shellui_hide.ld -o $@ $(STORE_STUB_BOOT_O) $(STORE_STUB_HOOKS_O)

$(STORE_FS_ELF): tools/download_browser_fullscreen.sh
	./tools/download_browser_fullscreen.sh
	@test -s $(STORE_FS_ELF)

$(STORE_HTML_H): frontend/store/index.html $(wildcard assets/*.svg) $(wildcard profiles/*.json) tools/gen_store_assets.py $(STORE_CA_BUNDLE) $(STORE_FS_ELF)
	@mkdir -p $(STORE_BUILD)
	$(PYTHON) tools/gen_store_assets.py \
	    --html-in frontend/store/index.html \
	    --html-out $(STORE_HTML_H) \
	    --ca-in $(STORE_CA_BUNDLE) \
	    --ca-out $(STORE_CA_H) \
	    --fs-elf $(STORE_FS_ELF) \
	    --fs-out $(STORE_FS_H)

$(STORE_CA_H): $(STORE_HTML_H)
	@test -s $@ || $(PYTHON) tools/gen_store_assets.py \
	    --html-in frontend/store/index.html \
	    --html-out $(STORE_HTML_H) \
	    --ca-in $(STORE_CA_BUNDLE) \
	    --ca-out $(STORE_CA_H) \
	    --fs-elf $(STORE_FS_ELF) \
	    --fs-out $(STORE_FS_H)

$(STORE_FS_H): $(STORE_CA_H)
	@test -s $@ || $(PYTHON) tools/gen_store_assets.py \
	    --html-in frontend/store/index.html \
	    --html-out $(STORE_HTML_H) \
	    --ca-in $(STORE_CA_BUNDLE) \
	    --ca-out $(STORE_CA_H) \
	    --fs-elf $(STORE_FS_ELF) \
	    --fs-out $(STORE_FS_H)

store: $(STORE_ELF)
manager: store

$(STORE_ELF): version-header $(STORE_HTML_H) $(STORE_CA_H) $(STORE_FS_H) $(STORE_STUB_BIN) $(SQLITE_OBJ) $(STORE_SRCS) $(wildcard store/*.h) include/browser_close.h include/proc_find.h include/home_placement.h include/shellui_hide.h include/shellui_hide_shared.h
	$(CC) $(STORE_CFLAGS) $(STORE_LDFLAGS) -o $@ $(STORE_SRCS) $(SQLITE_OBJ) $(STORE_LIBS)
	$(STRIP) $@

dev: page
	$(PYTHON) -m http.server 8123 --bind 127.0.0.1 --directory build/autoloader

clean:
	rm -rf $(STAGE) build/autoloader build/launcher $(STORE_BUILD)
	rm -f $(ELF) $(STORE_ELF) build/deps/nano-store/store.elf build/deps/nano-store/.deps.stamp $(REGISTRY) $(SQLITE_OBJ) include/wkali_version.h $(PROFILE_HEADER) $(PROFILE_MK) \
	      assets/param.json $(ICONS) frontend/installer-page/logo.svg $(PAYLOAD_LAUNCHER) build/deps/*/*-launcher.elf

.PHONY: all store manager profile version version-header print-version test test-native icons payload-deps page registry dev clean
