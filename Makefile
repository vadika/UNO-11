CXXFLAGS ?= -O2
CXX17 = $(CXX) $(CXXFLAGS) -std=c++17 -IEmulator
EMULATOR = $(wildcard Emulator/*.cpp)
HEADERS = $(wildcard Emulator/*.h)
HOST = tools/host.cpp $(EMULATOR)
DISK = build/net44/packs.bin

.PHONY: disk test test-host test-bsd
.DELETE_ON_ERROR:

disk: $(DISK)

$(DISK): build/host tools/disk.py tools/guest.py tools/rkfs.py $(shell find bsd -print)
	python3 tools/disk.py

build build/net44:
	mkdir -p $@

build/host: $(HOST) $(HEADERS) | build
	$(CXX17) $(HOST) -o $@

build/net44/offline: $(HOST) $(HEADERS) | build/net44
	$(CXX17) -DUNO11_44 $(HOST) -o $@

ifneq ($(wildcard /etc/NIXOS),)
SLIRP = -I$(shell nix-build --no-out-link '<nixpkgs>' -A libslirp.dev)/include \
        -L$(shell nix-build --no-out-link '<nixpkgs>' -A libslirp)/lib -lslirp
else
SLIRP = $(shell pkg-config --cflags --libs slirp)
endif

build/net44/host: $(HOST) $(HEADERS) tests/ethernet.h | build/net44
	$(CXX17) -DUNO11_44 -DUNO11_NET_TEST -Itests $(HOST) $(SLIRP) -o $@

build/bus: tests/bus.cpp $(EMULATOR) $(HEADERS) idf/main/autoboot.h | build
	$(CXX17) -DUNO11_44 $< $(EMULATOR) -o $@

build/check build/packs: build/%: tests/%.cpp $(HEADERS) | build
	$(CXX17) $< -o $@

build/lander: tests/lander.cpp tools/xy/main/lander.h tools/xy/main/trace.h idf/main/tek4010.h | build
	$(CXX17) -Itools/xy/main -Iidf/main $< -o $@

test: test-host test-bsd

test-host: build/bus build/check build/packs build/lander
	cmp Panel/Link.h Emulator/Link.h
	build/bus
	build/check
	build/packs
	build/lander

test-bsd: $(DISK) build/net44/offline build/net44/host
	PYTHONPATH=tools python3 tests/bootstrap.py
	PYTHONPATH=tools python3 tests/net44.py
