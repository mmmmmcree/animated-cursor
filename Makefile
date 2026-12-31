# Zero-CMake Linux Makefile (builds directly in WSL Ubuntu without -dev packages!)
CXX      ?= g++
CXXFLAGS ?= -std=c++23 -O2 -Wall -Wextra -DAC_APP_VERSION=\"1.1.0\" -Isrc -Ithird_party/imgui
IMGUI_FLAGS ?= -std=c++23 -O2 -w -Ithird_party/imgui
LDFLAGS  ?= -ldl -lpthread

OUT_DIR  := build-linux
OBJ_DIR  := $(OUT_DIR)/obj

IMGUI_SRCS := \
	third_party/imgui/imgui.cpp \
	third_party/imgui/imgui_draw.cpp \
	third_party/imgui/imgui_tables.cpp \
	third_party/imgui/imgui_widgets.cpp

CORE_SRCS := \
	src/core/canvas2d.cpp \
	src/core/config_store.cpp \
	src/core/ani_loader.cpp \
	src/core/particle_system.cpp \
	src/core/chase_physics.cpp \
	src/core/gltf_loader.cpp \
	src/core/cursor_sprites.cpp \
	src/core/hot_reload.cpp \
	src/core/sdf_rig.cpp \
	src/core/theme_registry.cpp \
	src/core/app_controller.cpp

THEME_SRCS := \
	src/themes/register_themes.cpp \
	src/themes/humanoid/humanoid_sprite_pack.cpp \
	src/themes/humanoid/humanoid_cosplay.cpp \
	src/themes/humanoid/humanoid_layers.cpp \
	src/themes/humanoid/humanoid_props.cpp \
	src/themes/humanoid/humanoid_animator.cpp \
	src/themes/humanoid/humanoid_mesh2d.cpp \
	src/themes/humanoid/humanoid_facial.cpp \
	src/themes/humanoid/humanoid_theme.cpp \
	src/themes/humanoid/humanoid_catalog.cpp \
	src/themes/model3d/model3d_theme.cpp \
	src/themes/model3d/model3d_clips.cpp \
	src/themes/agents/agent_theme.cpp \
	src/themes/ani_anime/ani_anime_theme.cpp \
	src/themes/toothless/toothless_theme.cpp \
	src/themes/dog/dog_sdf3d_scene.cpp \
	src/themes/dog/dog_renderer.cpp \
	src/themes/dog/dog_theme.cpp \
	src/themes/cat/cat_clips.cpp \
	src/themes/cat/cat_theme.cpp

GPU_SRCS := \
	src/gpu/vulkan/vulkan_backend.cpp

UI_SRCS := \
	src/ui/imgui_sw_renderer.cpp \
	src/ui/settings_panel.cpp

PLAT_SRCS := \
	src/platform/linux/x11_loader.cpp \
	src/platform/linux/linux_platform.cpp

IMGUI_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(IMGUI_SRCS))
LIB_OBJS   := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(CORE_SRCS) $(THEME_SRCS) $(GPU_SRCS) $(UI_SRCS) $(PLAT_SRCS))

APP_OBJ  := $(OBJ_DIR)/src/app/main.o
TEST_OBJ := $(OBJ_DIR)/tests/core_tests.o

.PHONY: all clean test

all: $(OUT_DIR)/AnimatedCursor $(OUT_DIR)/core_tests themes_copy

$(OBJ_DIR)/third_party/imgui/%.o: third_party/imgui/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(IMGUI_FLAGS) -c $< -o $@

$(OBJ_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(OUT_DIR)/AnimatedCursor: $(IMGUI_OBJS) $(LIB_OBJS) $(APP_OBJ)
	@mkdir -p $(OUT_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

$(OUT_DIR)/core_tests: $(IMGUI_OBJS) $(LIB_OBJS) $(TEST_OBJ)
	@mkdir -p $(OUT_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

themes_copy:
	@mkdir -p $(OUT_DIR)/themes
	cp -r themes/* $(OUT_DIR)/themes/

test: all
	cd $(OUT_DIR) && ./core_tests

clean:
	rm -rf $(OUT_DIR)
