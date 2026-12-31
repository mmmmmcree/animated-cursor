#pragma once

#include "core/canvas2d.h"
#include "core/types.h"
#include <array>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <vector>

namespace ac::gpu {

struct GpuSoftShadowCmd {
    float centerX = 0.0f;  // Physical px
    float centerY = 0.0f;
    float rx = 1.0f;       // Physical px
    float ry = 1.0f;
    float r = 0.0f;        // Straight RGB [0..1]
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;        // Alpha [0..1]
};

struct GpuVolumetricSpriteCmd {
    uint64_t colorTexId = 0;
    uint64_t surfaceTexId = 0;
    const uint8_t* colorPbgra = nullptr; // Source mip level 0 (premultiplied BGRA)
    int colorW = 0;
    int colorH = 0;
    const uint8_t* surfaceRgba = nullptr; // 64x64 [nx, ny, nz, depth]
    int surfaceDim = 64;

    // Affine transform mapping local DIP space -> physical pixel space:
    // px = a*lx + c*ly + tx, py = b*lx + d*ly + ty
    float matA = 1.0f, matB = 0.0f;
    float matC = 0.0f, matD = 1.0f;
    float matTx = 0.0f, matTy = 0.0f;
    float dstLeft = 0.0f, dstTop = 0.0f, dstRight = 0.0f, dstBottom = 0.0f;

    float alpha = 1.0f;
    float desaturate = 0.0f;
    float sharpBilinear = 0.0f; // 0 = bilinear, 1 = sharp bilinear
    float sharpPxPerSrcX = 1.0f;
    float sharpPxPerSrcY = 1.0f;

    float headYawRad = 0.0f;
    float bodyYawRad = 0.0f;
    float headPitchRad = 0.0f;
    float bodyPitchRad = 0.0f;
    float neckV = 0.54f;
    float parallaxStrength = 1.0f;
    float shadeStrength = 1.0f;
    float rimStrength = 1.0f;
    float groundAo = 1.0f;
    float flipSignX = 1.0f;
    float bodyMode = 0.0f;
    float bodyWidthPad = 1.0f;
    float rimR = 1.0f, rimG = 0.98f, rimB = 0.95f;

    bool useRowWarp = false;
    std::array<SpriteRowWarp, 32> rowWarps{};
};

enum class GpuParticleShape : uint8_t {
    SmokePuff = 0,
    Sparkle4 = 1,
    Ring = 2,
    SolidCircle = 3
};

struct GpuParticleCmd {
    GpuParticleShape shape = GpuParticleShape::SmokePuff;
    float centerX = 0.0f; // Physical px
    float centerY = 0.0f;
    float radius = 4.0f;  // Physical px
    float rotation = 0.0f;
    float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;
};

struct GpuMesh2DVert {
    float x = 0.0f;
    float y = 0.0f;
    float u = 0.0f;
    float v = 0.0f;
};

struct GpuMesh2DCmd {
    uint64_t colorTexId = 0; // 0 = white 1x1 tint texture
    const uint8_t* colorPbgra = nullptr;
    int colorW = 0;
    int colorH = 0;
    std::vector<GpuMesh2DVert> vertices;
    std::vector<uint16_t> indices;
    uint8_t layerPass = 0; // 0 = behind volumetric sprites, 1 = overlay on top of sprites
    bool dynamicTexture = false;
    float alpha = 1.0f;
    float desaturate = 0.0f;
    float sharpBilinear = 0.0f;
    float sharpPxPerSrcX = 1.0f;
    float sharpPxPerSrcY = 1.0f;
    float tintR = 1.0f;
    float tintG = 1.0f;
    float tintB = 1.0f;
};

struct GpuVertex3D {
    float px = 0.0f, py = 0.0f, pz = 0.0f;
    float nx = 0.0f, ny = 1.0f, nz = 0.0f;
    float u = 0.0f, v = 0.0f;
    uint8_t j[4]{0, 0, 0, 0};
    float w[4]{0.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(GpuVertex3D) == 52, "GpuVertex3D layout mismatch");

// Values are also read by kMesh3DToonPs via gParams1.z.
enum class ToonMaterial : uint8_t {
    Generic = 0, Skin = 1, Hair = 2, Eye = 3, Cloth = 4, Metal = 5
};

struct GpuMesh3DSubmesh {
    uint64_t meshId = 0;
    uint64_t baseColorTexId = 0;
    const uint8_t* texRgba = nullptr; // Premultiplied BGRA8888 (DXGI_FORMAT_B8G8R8A8_UNORM)
    int texW = 0;
    int texH = 0;
    const GpuVertex3D* verts = nullptr;
    uint32_t vertCount = 0;
    const uint32_t* indices = nullptr;
    uint32_t indexCount = 0;
    float baseColor[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float outlineWidth = 0.0045f;
    float metallicHint = 0.0f;
    float alphaCutoff = 0.45f;
    ToonMaterial toonMaterial = ToonMaterial::Generic;
    bool doubleSided = false;
    bool alphaMask = false;
    // Optional directional face mask on UV0, using an opaque BGRA8 red channel.
    bool faceSdfMirrorU = false;
    float faceSdfThreshold = 0.0f;
    uint64_t faceSdfTexId = 0;
    const uint8_t* faceSdfPixels = nullptr;
    int faceSdfW = 0, faceSdfH = 0;
    // Only morphing primitives own vertex data. Copies of the frame share its lifetime.
    std::shared_ptr<GpuVertex3D[]> morphedVertices;
};

struct GpuMesh3DCmd {
    std::array<float, 16> viewProj{};
    std::array<float, 16> model{};
    float lightDir[3]{0.35f, 0.72f, 0.60f};
    float rimColor[3]{0.85f, 0.94f, 1.00f};
    float globalAlpha = 1.0f;
    float outlineScale = 1.0f;
    std::array<float, 64 * 16> boneMatrices{};
    uint32_t boneCount = 0;
    std::vector<GpuMesh3DSubmesh> submeshes;
};

inline bool supersampleMesh(int width, int height) {
    return width > 0 && height > 0 && width <= 384 && height <= 384;
}

struct GpuFloat4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

struct GpuDogSdf3DCmd {
    GpuFloat4 viewInfo{};        // viewW, viewH, originX, originY
    GpuFloat4 camInfo{};         // effScale, floorY, shadowAlpha, shadowScale
    GpuFloat4 miscInfo{};        // stickerBorderW, globalAlpha, breedId, headScale

    GpuFloat4 allBound{};        // cx, cy, cz, r
    GpuFloat4 headBound{};
    GpuFloat4 bodyBound{};
    GpuFloat4 legsBound{};
    GpuFloat4 tailBound{};

    GpuFloat4 pelvis{};          // xyz + r
    GpuFloat4 mid{};
    GpuFloat4 chest{};
    GpuFloat4 neckEnd{};
    GpuFloat4 bx{};
    GpuFloat4 by{};
    GpuFloat4 bz{};
    GpuFloat4 ruffCenter{};      // xyz + r
    GpuFloat4 ruffSideL{};
    GpuFloat4 ruffSideR{};
    GpuFloat4 rumpL{};
    GpuFloat4 rumpR{};

    std::array<GpuFloat4, 4> legHip{};
    std::array<GpuFloat4, 4> legKnee{};
    std::array<GpuFloat4, 4> legPaw{};
    std::array<GpuFloat4, 4> legFoot{};
    GpuFloat4 legFlags{};        // sockHeight, pawRadius, legRTopFront, legRTopRear

    std::array<GpuFloat4, 7> tailPts{}; // xyz + r
    GpuFloat4 tailInfo{};        // tailSegCount, tailTipStartU (normalized), hasTailTip, hasRumpPatch

    GpuFloat4 headPos{};
    GpuFloat4 hx{};
    GpuFloat4 hy{};
    GpuFloat4 hz{};
    GpuFloat4 craniumR{};        // rx, ry, rz, skullBlendK
    GpuFloat4 snoutOff{};        // ox, oy, oz, snoutPitch
    GpuFloat4 snoutR{};          // rx, ry, rz, snoutRoundness
    GpuFloat4 snoutTaper{};      // taperX, taperY, earMelt, hasChestBib
    GpuFloat4 cheekOff{};        // ox, oy, oz, earKind
    GpuFloat4 cheekR{};          // rx, ry, rz, earPitch
    GpuFloat4 earBase{};         // baseX, baseY, baseZ, rBase
    GpuFloat4 earTip{};          // tipX, tipY, tipZ, rTip
    GpuFloat4 earExtra{};        // earSplay, earFlop, earThRatio, accessoryKind
    GpuFloat4 flopBase{};        // x, y, z, rBase (head-local, x>=0 mirrored)
    GpuFloat4 flopMid{};         // x, y, z, rMid
    GpuFloat4 flopTip{};         // x, y, z, rTip

    GpuFloat4 collarPos{};       // xyz + majorR
    GpuFloat4 collarAxis{};      // xyz + tubeR
    GpuFloat4 collarFwd{};       // xyz + faceMaskKind
    GpuFloat4 collarCol{};
    GpuFloat4 accAccentCol{};
    GpuFloat4 accPatternCol{};

    GpuFloat4 furCol{};
    GpuFloat4 shadowTintCol{};
    GpuFloat4 markingCol{};      // rgb + markingAlpha
    GpuFloat4 innerEarCol{};
    GpuFloat4 floppyEarCol{};

    GpuFloat4 eyeGeom{};         // eyeAz, eyeEl, eyeRx, eyeRy
    GpuFloat4 eyeState{};        // eyeSlant, eyeOpen, eyeHappy, eyeDizzy
    GpuFloat4 eyeExtra{};        // irisMode, eyeRimW, pupilScale, fxPhase
    GpuFloat4 eyeFillCol{};
    GpuFloat4 eyeRimCol{};
    GpuFloat4 irisOuterCol{};
    GpuFloat4 irisInnerCol{};

    GpuFloat4 browGeom{};        // browAz, browEl, browRx, browRy
    GpuFloat4 browInfo{};        // browKind, hasPawSocks, noseShape, lipCornerDots
    GpuFloat4 browCol{};

    GpuFloat4 noseGeom{};        // noseEl, noseRx, noseRy, mouthEl
    GpuFloat4 noseCol{};
    GpuFloat4 mouthGeom{};       // mouthOpen, tongueOut, smileHalfW, smileDip
    GpuFloat4 mouthExtra{};      // smileLift, smileLineW, tongueWScale, rootY (for paw socks)
    GpuFloat4 mouthCol{};
    GpuFloat4 blushGeom{};       // blushAz, blushEl, blushRx, blushRy
    GpuFloat4 blushCol{};

    GpuFloat4 furStyle{};        // bodyFurAmp, ruffTailFurAmp, furFreq, furVelvet
    GpuFloat4 cheekFluff{};      // upperCheekX, upperCheekY, upperCheekR, earScoopScale
    GpuFloat4 maneLowL{};        // xyz + r (world-space lower-left fluffy chest/shoulder mane)
    GpuFloat4 maneLowR{};        // xyz + r (world-space lower-right fluffy chest/shoulder mane)
};
static_assert(sizeof(GpuDogSdf3DCmd) == 1488, "GpuDogSdf3DCmd must match DogSdfCB (93 float4s)");
static_assert(sizeof(GpuDogSdf3DCmd) % 16 == 0, "GpuDogSdf3DCmd must be 16-byte aligned");
static_assert(std::is_trivially_copyable_v<GpuDogSdf3DCmd>, "GpuDogSdf3DCmd must be trivially copyable");

struct GpuFrameScene {
    int widthPx = 0;
    int heightPx = 0;
    uint8_t globalAlpha = 255;
    bool hasVolumetricScene = false;
    bool hasDogSdf3D = false;
    GpuDogSdf3DCmd dogSdf3D{};
    std::vector<GpuSoftShadowCmd> shadows;
    std::vector<GpuVolumetricSpriteCmd> sprites;
    std::vector<GpuMesh2DCmd> meshes2D;
    std::vector<GpuMesh3DCmd> meshes3D;
    std::vector<GpuParticleCmd> particles;

    bool hasDrawableContent() const {
        return hasVolumetricScene || hasDogSdf3D ||
               !shadows.empty() || !sprites.empty() ||
               !meshes2D.empty() || !meshes3D.empty() || !particles.empty();
    }

    void clear() {
        widthPx = 0;
        heightPx = 0;
        globalAlpha = 255;
        hasVolumetricScene = false;
        hasDogSdf3D = false;
        shadows.clear();
        sprites.clear();
        meshes2D.clear();
        meshes3D.clear();
        particles.clear();
    }
};

} // namespace ac::gpu
