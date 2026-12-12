# Makefile — Intel Scorpius Peak PCIe Bluetooth (8086:E476) Build Kit for macOS 26 Tahoe
#
# Targets:
#   make all      - Build IntelPCIeBluetoothTransport.kext, btintel-ctl, btintel-vhcid
#   make kext     - Build IntelPCIeBluetoothTransport.kext against acidanthera/MacKernelSDK
#   make cli      - Build btintel-ctl (Stages B1-B2 bring-up & HCI diagnostic CLI)
#   make vhcid    - Build & ad-hoc sign btintel-vhcid (Stage B3 IOUSBHostControllerInterface daemon)
#   make verify   - Verify Mach-O headers, _kmod_info symbol, entitlements, and firmware SHA-256
#   make clean    - Remove build artifacts

SHELL := /bin/bash

MACKERNELSDK ?= $(CURDIR)/MacKernelSDK
BUILD_DIR    ?= $(CURDIR)/build
OBJ_DIR      := $(BUILD_DIR)/obj

KEXT_NAME    := IntelPCIeBluetoothTransport
KEXT_BUNDLE  := $(BUILD_DIR)/$(KEXT_NAME).kext
KEXT_MACOS   := $(KEXT_BUNDLE)/Contents/MacOS
KEXT_BIN     := $(KEXT_MACOS)/$(KEXT_NAME)
KEXT_PLIST   := $(KEXT_BUNDLE)/Contents/Info.plist

CLI_BIN      := $(BUILD_DIR)/btintel-ctl
VHCID_BIN    := $(BUILD_DIR)/btintel-vhcid

CC           := clang
CXX          := clang++
CODESIGN     := codesign

SDK_HEADERS  := $(MACKERNELSDK)/Headers
KMOD_LIB     := $(MACKERNELSDK)/Library/x86_64/libkmod.a

KEXT_COMMON_FLAGS := \
	-arch x86_64 \
	-mkernel \
	-fapple-kext \
	-fno-builtin \
	-fno-common \
	-fno-stack-protector \
	-mno-red-zone \
	-Os \
	-Wall -Wextra -Wno-unused-parameter \
	-mmacosx-version-min=12.0 \
	-DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT \
	-I$(SDK_HEADERS) \
	-I$(SDK_HEADERS)/bsd \
	-I$(SDK_HEADERS)/libkern \
	-Isrc/kext

KEXT_CFLAGS   := $(KEXT_COMMON_FLAGS) -std=gnu11
KEXT_CXXFLAGS := $(KEXT_COMMON_FLAGS) -std=c++17 -fno-rtti -fno-exceptions

KEXT_LDFLAGS  := \
	-arch x86_64 \
	-mkernel \
	-fapple-kext \
	-nostdlib \
	-mmacosx-version-min=12.0 \
	-Xlinker -kext

USER_CXXFLAGS := \
	-arch x86_64 \
	-std=c++17 \
	-O2 \
	-Wall -Wextra \
	-mmacosx-version-min=12.0 \
	-Isrc/kext

VHCID_OBJCXXFLAGS := \
	-arch x86_64 \
	-ObjC++ \
	-std=c++17 \
	-fobjc-arc \
	-O2 \
	-Wall -Wextra \
	-mmacosx-version-min=12.0 \
	-Isrc/kext

KEXT_HDRS := \
	src/kext/btintel_pcie_regs.h \
	src/kext/btintel_userclient_shared.h \
	src/kext/IntelPCIeBluetoothTransport.hpp

.PHONY: all kext cli vhcid verify clean check-sdk

all: kext cli vhcid

check-sdk:
	@if [ ! -d "$(SDK_HEADERS)/IOKit" ] || [ ! -f "$(KMOD_LIB)" ]; then \
		echo "ERROR: MacKernelSDK not found at $(MACKERNELSDK)"; \
		echo "Run: git clone --depth 1 https://github.com/acidanthera/MacKernelSDK $(MACKERNELSDK)"; \
		exit 1; \
	fi

$(OBJ_DIR) $(KEXT_MACOS):
	@mkdir -p $@

$(OBJ_DIR)/IntelPCIeBluetoothTransport.o: src/kext/IntelPCIeBluetoothTransport.cpp $(KEXT_HDRS) | check-sdk $(OBJ_DIR)
	$(CXX) $(KEXT_CXXFLAGS) -c $< -o $@

$(OBJ_DIR)/kmod_info.o: src/kext/kmod_info.c | check-sdk $(OBJ_DIR)
	$(CC) $(KEXT_CFLAGS) -c $< -o $@

$(KEXT_BIN): $(OBJ_DIR)/IntelPCIeBluetoothTransport.o $(OBJ_DIR)/kmod_info.o | $(KEXT_MACOS)
	$(CXX) $(KEXT_LDFLAGS) $^ $(KMOD_LIB) -o $@

$(KEXT_PLIST): src/kext/Info.plist | $(KEXT_MACOS)
	@cp $< $@

kext: $(KEXT_BIN) $(KEXT_PLIST)
	$(CODESIGN) --force --sign - --timestamp=none $(KEXT_BUNDLE)
	@echo "[OK] Built $(KEXT_BUNDLE)"

$(CLI_BIN): src/cli/btintel-ctl.cpp src/kext/btintel_pcie_regs.h src/kext/btintel_userclient_shared.h | $(BUILD_DIR)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(USER_CXXFLAGS) src/cli/btintel-ctl.cpp -framework IOKit -framework CoreFoundation -o $@
	$(CODESIGN) --force --sign - --timestamp=none $@
	@echo "[OK] Built $(CLI_BIN)"

cli: $(CLI_BIN)

$(VHCID_BIN): src/vhcid/btintel-vhcid.mm src/vhcid/entitlements.plist src/kext/btintel_pcie_regs.h src/kext/btintel_userclient_shared.h | $(BUILD_DIR)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(VHCID_OBJCXXFLAGS) src/vhcid/btintel-vhcid.mm -framework Foundation -framework IOKit -framework IOUSBHost -o $@
	$(CODESIGN) --force --sign - --timestamp=none --entitlements src/vhcid/entitlements.plist $@
	@echo "[OK] Built & entitled $(VHCID_BIN)"

vhcid: $(VHCID_BIN)

$(BUILD_DIR):
	@mkdir -p $@

verify: all
	@echo "=== Verifying Built Artifacts ==="
	file $(KEXT_BIN) $(CLI_BIN) $(VHCID_BIN)
	otool -hv $(KEXT_BIN) | grep -qE "KEXT_BUNDLE|KEXT" && echo "[OK] KEXT Mach-O filetype = KEXT_BUNDLE"
	nm -gU $(KEXT_BIN) | grep -q "_kmod_info" && echo "[OK] _kmod_info symbol exported"
	plutil -lint $(KEXT_PLIST)
	plutil -lint src/vhcid/entitlements.plist
	plutil -lint src/vhcid/com.oxpx2.btintel-vhcid.plist
	$(CODESIGN) -dv --entitlements :- $(VHCID_BIN) 2>&1 | grep -q "com.apple.developer.usb.host-controller-interface" && echo "[OK] VHCI entitlement embedded"
	(cd firmware && shasum -a 256 -c SHA256SUMS.txt)
	@echo "=== All verification checks PASSED ==="

clean:
	rm -rf $(BUILD_DIR)
