# OnlyKey simulator: builds the OnlyKey firmware as a Linux (or macOS) program.
#
#   make            build build/onlykey-sim
#   make clean
#
# Libraries are compiled the way the Arduino IDE compiles legacy-layout
# libraries: the .c/.cpp files in the library folder and in its utility/
# folder (not recursively).

# OnlyKey-Firmware and libraries are git submodules:
#   git submodule update --init
FW := OnlyKey-Firmware
LIB := libraries
ifneq ($(words $(wildcard $(FW)/OnlyKey/OnlyKey.ino $(LIB)/onlykey/okcore.h)),2)
$(error $(FW) or $(LIB) is empty: run 'git submodule update --init')
endif
BUILD := build

# Libraries replaced by the simulator (hardware drivers) or not used by the firmware.
SKIP_LIBS := Adafruit_NeoPixel WS2812Serial flashkinetis InternalTemperature T3Mac justhashtweetnacl randombytes
LIBS := $(filter-out $(SKIP_LIBS),$(notdir $(patsubst %/,%,$(wildcard $(LIB)/*/))))

# tinycbor's stdio pretty-printer and JSON converter are not part of the firmware.
SKIP_SRCS := $(LIB)/tinycbor/cborpretty_stdio.c $(LIB)/tinycbor/cbortojson.c $(LIB)/tinycbor/open_memstream.c

LIB_SRCS := $(filter-out $(SKIP_SRCS),$(foreach l,$(LIBS),$(wildcard $(LIB)/$(l)/*.c $(LIB)/$(l)/*.cpp $(LIB)/$(l)/utility/*.c $(LIB)/$(l)/utility/*.cpp)))
FW_SRCS := $(FW)/usb_desc.c $(FW)/usb_rawhid.c $(FW)/usb_keyboard.c $(FW)/keylayouts.c
# The other source files in the sketch folder, which the Arduino IDE compiles
# alongside the sketch (ok_fault.cpp).
FW_SRCS += $(wildcard $(FW)/OnlyKey/*.c $(FW)/OnlyKey/*.cpp)
SIM_SRCS := $(wildcard src/*.cpp)
# macOS: only the socket backend (gadget and UHID are Linux kernel interfaces).
# Build with GCC (e.g. make CC=gcc-14 CXX=g++-14 from Homebrew): the firmware
# relies on GCC's -fpermissive.
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
SIM_SRCS := $(filter-out src/backend_gadget.cpp src/backend_uhid.cpp,$(SIM_SRCS))
endif
SKETCH := $(FW)/OnlyKey/OnlyKey.ino

SRCS := $(SIM_SRCS) $(FW_SRCS) $(LIB_SRCS)
OBJS := $(patsubst %,$(BUILD)/obj/%.o,$(SRCS)) $(BUILD)/obj/sketch.o

# include/ first: it shadows the Teensy core and the hardware libraries.
# include/quote holds Time.h, which the firmware includes as "Time.h": it is
# searched only for #include "...", so that on a case-insensitive file system
# (macOS) it does not stand in for the system's <time.h>.
INCLUDES := -iquote include/quote -Iinclude -I$(FW) $(foreach l,$(LIBS),-I$(LIB)/$(l)) -I$(LIB)/onlykey/utility

DEFS := -DONLYKEY_SIM -DUSB_RAWHID -DLAYOUT_US_ENGLISH -DF_CPU=96000000 -DARDUINO=10819 -DTEENSYDUINO=159
WARN := -w
OPT ?= -O2 -g
CFLAGS := $(OPT) $(WARN) $(DEFS) $(INCLUDES) -fno-strict-aliasing -fwrapv -pthread -MMD -MP
CXXFLAGS := $(CFLAGS) -std=gnu++17 -fpermissive -fno-exceptions -fno-rtti
# The libraries rely on C89-era implicit conversions; GCC 14 makes those errors by default.
CONLY := -std=gnu11 -fpermissive
LDFLAGS := -pthread

# Mach-O has no symbol aliases (GCC stops with an internal error on them).
# usb_desc.c declares its USB string descriptors as weak aliases of the
# defaults it defines, which nothing else overrides, so name the defaults
# directly and drop the alias attribute. DARWIN_USB_DESC=1 tries this on Linux.
ifneq ($(filter Darwin,$(UNAME_S))$(DARWIN_USB_DESC),)
$(BUILD)/obj/$(FW)/usb_desc.c.o: CFLAGS += \
	-Dusb_string_manufacturer_name=usb_string_manufacturer_name_default \
	-Dusb_string_product_name=usb_string_product_name_default \
	-Dusb_string_serial_number=usb_string_serial_number_default \
	'-Dalias(x)=unused'
endif

# V=1 shows the compiler command lines.
ifeq ($(V),1)
Q :=
else
Q := @
endif

$(BUILD)/onlykey-sim: $(OBJS)
	@echo "  LINK    $@"
	$(Q)$(CXX) $(LDFLAGS) -o $@ $^

$(BUILD)/obj/%.c.o: %.c
	@mkdir -p $(dir $@)
	@echo "  CC      $<"
	$(Q)$(CC) $(CONLY) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/%.cpp.o: %.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX     $<"
	$(Q)$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/obj/src/%.cpp.o: src/%.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX     $<"
	$(Q)$(CXX) $(CXXFLAGS) -Wall -Wno-unused-function -c $< -o $@

$(BUILD)/sketch_prototypes.h: $(SKETCH) scripts/gen-prototypes.py
	@mkdir -p $(dir $@)
	$(Q)python3 scripts/gen-prototypes.py $< $@

$(BUILD)/obj/sketch.o: sketch/OnlyKey.cpp $(SKETCH) $(BUILD)/sketch_prototypes.h
	@mkdir -p $(dir $@)
	@echo "  CXX     $(SKETCH)"
	$(Q)$(CXX) $(CXXFLAGS) -I$(BUILD) -c $< -o $@

clean:
	rm -rf $(BUILD)

.PHONY: clean
-include $(OBJS:.o=.d)
