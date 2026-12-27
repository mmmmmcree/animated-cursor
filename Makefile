# Zero-CMake Linux Makefile (builds directly in WSL Ubuntu without -dev packages!)
CXX      ?= g++
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -Isrc
LDFLAGS  ?= -ldl -lpthread

OUT_DIR  := build-linux
OBJ_DIR  := $(OUT_DIR)/obj

CORE_SRCS := \
	src/core/canvas2d.cpp \
	src/core/config_store.cpp \
	src/core/ani_loader.cpp \
	src/core/particle_system.cpp \
	src/core/theme_registry.cpp \
	src/core/app_controller.cpp

THEME_SRCS := \
	src/themes/register_themes.cpp \
	src/themes/ani_anime/ani_anime_theme.cpp \
	src/themes/cat/cat_theme.cpp \
	src/themes/slime/slime_theme.cpp

PLAT_SRCS := \
	src/platform/linux/x11_loader.cpp \
	src/platform/linux/linux_platform.cpp

LIB_SRCS := $(CORE_SRCS) $(THEME_SRCS) $(PLAT_SRCS)
LIB_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(LIB_SRCS))

APP_OBJ  := $(OBJ_DIR)/src/app/main.o
TEST_OBJ := $(OBJ_DIR)/tests/core_tests.o

.PHONY: all clean test

all: $(OUT_DIR)/AnimatedCursor $(OUT_DIR)/core_tests themes_copy

$(OBJ_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(OUT_DIR)/AnimatedCursor: $(LIB_OBJS) $(APP_OBJ)
	@mkdir -p $(OUT_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

$(OUT_DIR)/core_tests: $(LIB_OBJS) $(TEST_OBJ)
	@mkdir -p $(OUT_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

themes_copy:
	@mkdir -p $(OUT_DIR)/themes
	cp -r themes/* $(OUT_DIR)/themes/

test: all
	cd $(OUT_DIR) && ./core_tests

clean:
	rm -rf $(OUT_DIR)
