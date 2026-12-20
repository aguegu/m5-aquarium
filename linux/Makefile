# The aquarium on Linux: the game's sources, the shim in this directory, and
# LovyanGFX (the drawing; the shim writes the framebuffer) built as a library.
#
#   make LGFX=/path/to/LovyanGFX        (default: next to this repo)
#   ./m5-aquarium                       (AQUA_FB=/dev/fb0, AQUA_FPS=30, AQUA_DATA=~/.local/share/m5-aquarium)

LGFX    ?= ../../LovyanGFX
# The tank's size: the Ultra W's panel. 320x240 is the CoreS3's (src/config.h).
AQUA_W  ?= 480
AQUA_H  ?= 480
# The screen is the input (src/config.h): tap to feed / knock, hold to switch scenes.
AQUA_TOUCH ?= 1
SRC      = ../src
OUT      = build
FLAGS    = -O2 -ffunction-sections -fdata-sections -DLGFX_LINUX_FB
CFLAGS   = $(FLAGS) -I$(LGFX)/src
CXXFLAGS = $(FLAGS) -DAQUA_W=$(AQUA_W) -DAQUA_H=$(AQUA_H) -DAQUA_TOUCH=$(AQUA_TOUCH) -std=c++17 -Iinclude -I$(SRC) -I$(LGFX)/src
LDFLAGS  = -Wl,--gc-sections
LDLIBS   = -lpthread

# LovyanGFX's core only: the efont/IPA bitmap fonts (118 MB of C) are not
# built; the aquarium draws no text, and --gc-sections drops the references.
LGFX_SRC = $(wildcard $(LGFX)/src/lgfx/utility/*.c $(LGFX)/src/lgfx/v1/*.cpp \
             $(LGFX)/src/lgfx/v1/panel/*.cpp $(LGFX)/src/lgfx/v1/touch/*.cpp)
LGFX_OBJ = $(patsubst $(LGFX)/src/%,$(OUT)/lgfx/%.o,$(LGFX_SRC))

# The game: everything in src/ but the NimBLE link, stubbed here for now.
GAME_SRC = $(filter-out $(SRC)/ble_link.cpp,$(wildcard $(SRC)/*.cpp))
GAME_OBJ = $(patsubst $(SRC)/%,$(OUT)/game/%.o,$(GAME_SRC))
SHIM_OBJ = $(OUT)/shim/shim.cpp.o $(OUT)/shim/ble_link_stub.cpp.o

all: m5-aquarium

$(OUT)/lgfx/%.c.o: $(LGFX)/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
$(OUT)/lgfx/%.cpp.o: $(LGFX)/src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@
$(OUT)/game/%.cpp.o: $(SRC)/%.cpp $(wildcard $(SRC)/*.h include/*.h)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@
$(OUT)/shim/%.cpp.o: %.cpp $(wildcard $(SRC)/*.h include/*.h)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(OUT)/liblgfx.a: $(LGFX_OBJ)
	$(AR) rcs $@ $^

m5-aquarium: $(GAME_OBJ) $(SHIM_OBJ) $(OUT)/liblgfx.a
	$(CXX) $(LDFLAGS) $^ -o $@ $(LDLIBS)

clean:
	rm -rf $(OUT) m5-aquarium

.PHONY: all clean
