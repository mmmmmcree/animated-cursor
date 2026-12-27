#pragma once

#include "core/canvas2d.h"
#include "imgui.h"
#include <cstdint>
#include <unordered_map>

namespace ac::ui {

class ImguiSwRenderer {
public:
    void init(ImGuiIO& io);
    void shutdown();

    void registerPreviewTexture(ImTextureID id, const Canvas2D* canvas);
    void render(ImDrawData* drawData, Canvas2D& target, uint32_t clearColorBgra = 0xFF1E1B24u);

private:
    struct TexView {
        int width = 0;
        int height = 0;
        const uint8_t* pixels = nullptr;
        bool isPremultipliedBgra = false; // true = Canvas2D preview, false = ImTextureData RGBA32/Alpha8
        bool isAlpha8 = false;
    };

    void syncTextures(ImDrawData* drawData);
    void sampleTex(const TexView& tex, float u, float v, float& outR, float& outG, float& outB, float& outA) const;
    void drawTriangle(
        Canvas2D& target,
        const ImDrawVert& v0,
        const ImDrawVert& v1,
        const ImDrawVert& v2,
        const ImVec4& clip,
        const TexView* tex,
        bool isWhiteTex);

    std::unordered_map<ImTextureID, TexView> textures_;
};

} // namespace ac::ui
