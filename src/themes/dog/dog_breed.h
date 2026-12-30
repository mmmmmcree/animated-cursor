#pragma once

#include "core/sdf_rig.h"
#include "core/types.h"
#include <algorithm>
#include <array>
#include <cstdint>

namespace ac {

enum class DogBreed : uint8_t {
    Samoyed = 0,
    Shiba   = 1,
    Golden  = 2,
    Corgi   = 3,
    Husky   = 4,
    Count   = 5
};

enum class DogEarKind : uint8_t {
    FluffyUpright,
    PointedUpright,
    FloppyDrop,
    CorgiRadar,
    WolfHighUpright
};

enum class DogTailKind : uint8_t {
    PlumeCurl,
    DonutCurl,
    FeatheredWag,
    BobtailNub,
    SickleBrush
};

enum class DogIrisMode : uint8_t {
    Solid,
    LowerCrescent,
    FullRing
};

enum class DogBrowKind : uint8_t {
    None,
    MaroDots,
    GentleArc,
    CoolSlant
};

enum class DogFaceMaskKind : uint8_t {
    None,
    ShibaUrajiroM,
    GoldenSoftMuzzle,
    CorgiBlazeWrap,
    HuskyTridentMask
};

enum class DogNoseShape : uint8_t {
    PlushHeart,
    FoxShield,
    RetrieverBroad,
    CorgiButton,
    WolfDiamond
};

enum class DogAccessoryKind : uint8_t {
    CollarBell    = 0,
    Bandana       = 1,
    BowtieCollar  = 2,
    ExpeditionTag = 3
};

struct DogAccessorySpec {
    DogAccessoryKind kind = DogAccessoryKind::CollarBell;
    ColorF primary{};
    ColorF accent{};
    ColorF pattern{};
};

struct DogHeadSculpt {
    Vec3 craniumR{23.0f, 19.6f, 20.5f};
    Vec3 snoutOffset{0.0f, -4.5f, 15.2f};
    Vec3 snoutR{10.2f, 8.4f, 12.2f};
    float snoutPitch = 0.05f;
    float snoutTaperX = 0.72f;     // tip width ratio relative to snout base (<1 tapers to wedge)
    float snoutTaperY = 0.76f;     // tip height ratio relative to snout base
    float snoutRoundness = 3.2f;   // 3D rounded box/wedge corner fillet radius
    Vec3 cheekOffset{15.2f, -5.0f, 3.0f};
    Vec3 cheekR{0.0f, 0.0f, 0.0f}; // x <= 0 disables cheek puffs
    float skullBlendK = 3.8f;
    float earMelt = 2.0f;

    // Body-anchored neck ruff & rump puffs
    Vec3 ruffOffset{0.0f, 1.5f, 4.8f};
    float ruffCenterR = 0.0f;
    float ruffSideX = 0.0f;
    float ruffSideR = 0.0f;
    float rumpPuffR = 0.0f;

    // Coat fluffiness & Samoyed/breed facial sculpt extensions
    float bodyFurAmp = 0.0f;
    float ruffTailFurAmp = 0.0f;
    float furFreq = 0.42f;
    float furVelvet = 0.08f;
    Vec3 upperCheekOffset{0.0f, 0.0f, 0.0f};
    float upperCheekR = 0.0f;
    float earScoopScale = 1.0f;
    Vec3 maneLowOffset{0.0f, 0.0f, 0.0f};
    float maneLowR = 0.0f;
    float collarRadiusPad = 0.0f;
};

struct DogFaceSpec {
    // Eyes
    float eyeAz = 0.44f;
    float eyeEl = 0.17f;
    float eyeRx = 5.0f;
    float eyeRy = 4.8f;
    float eyeSlantRad = 0.0f;      // + tilts outer corner UP, - tilts outer corner DOWN
    float eyeCornerPinch = 0.0f;   // 0=round, 0.35=almond, 0.50=slanted fox
    float eyeUpperArch = 1.0f;     // <1 gently flattens upper lid
    ColorF eyeFill{};
    ColorF eyeRim{};               // alpha > 0 strokes kohl/eyeliner rim
    float eyeRimW = 1.3f;
    DogIrisMode irisMode = DogIrisMode::Solid;
    ColorF irisOuter{};
    ColorF irisInner{};
    float pupilScale = 0.58f;
    float catchlightScale = 1.0f;

    // Brows
    DogBrowKind browKind = DogBrowKind::None;
    ColorF browColor{};
    float browAz = 0.33f;
    float browEl = 0.48f;
    float browRx = 3.0f;
    float browRy = 1.8f;

    // Nose
    float noseEl = 0.24f;
    float noseRx = 3.1f;
    float noseRy = 2.1f;
    DogNoseShape noseShape = DogNoseShape::FoxShield;
    ColorF noseColor{};

    // Mouth
    float mouthEl = -0.18f;
    float smileHalfW = 5.8f;
    float smileDip = 1.5f;
    float smileCornerLift = 1.3f;
    float smileLineW = 1.3f;
    bool lipCornerDots = false;
    ColorF mouthLine{};
    float tongueWidthScale = 1.0f;

    // Blush
    ColorF blush{}; // alpha == 0 disables cheek blush
    float blushAz = 0.64f;
    float blushEl = -0.07f;
    float blushRx = 4.0f;
    float blushRy = 2.1f;
};

struct DogMarkingSpec {
    DogFaceMaskKind faceMask = DogFaceMaskKind::None;
    ColorF primary{};
    float muzzleAlpha = 1.0f;
    bool hasChestBib = false;
    float chestBibW = 9.6f;
    float chestBibH = 10.6f;
    bool hasPawSocks = false;
    bool hasRumpPatch = false;
    bool hasLightTailTip = false;
};

struct DogBreedSpec {
    const char* variantName = "";

    // Coat & FX palette
    ColorF fur{};
    ColorF shadowTint{};   // Cool/warm ambient bounce tint for 3D clay volume
    ColorF outerOutline{}; // Used only for subtle legacy accent references
    ColorF rim{};
    ColorF innerEar{};
    ColorF floppyEarFill{};
    ColorF floppyEarStroke{};
    ColorF lid{};
    ColorF accentColor{};
    ColorF fxColor{};

    // Body proportions
    float standPelvisY = 22.0f;
    float standChestY = 25.0f;
    float standHeadY = 45.0f;
    float pelvisZ = -15.5f;
    float chestZ = 12.5f;
    float headZ = 23.5f;
    float legBoneLen = 10.6f;
    float frontLegX = 10.5f;
    float rearLegX = 10.8f;
    float bodyRadiusScale = 1.0f;

    // Limb & step traits
    float pawOffsetY = 4.4f;
    float legRTopFront = 7.4f;
    float legRTopRear = 8.5f;
    float legRPaw = 5.2f;
    float maxStepH = 8.5f;
    float sitTongueOut = 0.0f;

    // Ears & tail geometry
    DogEarKind earKind = DogEarKind::PointedUpright;
    DogTailKind tailKind = DogTailKind::DonutCurl;
    int tailSegs = 12;
    float tailLen = 36.0f;
    float tailR0 = 4.8f;
    float tailRMid = 5.2f;
    float tailR1 = 3.6f;
    float tailBaseLift = 0.90f;
    float tailCurlUp = 2.50f;
    float tailWagFreq = 5.8f;
    float tailWagAmp = 0.30f;

    DogHeadSculpt sculpt{};
    DogFaceSpec face{};
    DogMarkingSpec marking{};
    DogAccessorySpec accessory{};
};

inline const DogBreedSpec& dogBreedSpec(DogBreed breed) {
    static const std::array<DogBreedSpec, 5> kSpecs = {{
        // 0: Samoyed — Cloud-fluffy smiling Nordic Spitz (broad plush heart-framed face, thick rounded-triangle
        //    wide-set ears with soft blush inside, multi-lobe lion-mane ruff, thick snowy legs, sky-blue collar + golden bell)
        {
            "萨摩耶 · 微笑天使",
            ColorF::fromHex(0xF7F9FC),          // fur (radiant snowy off-white leaving highlight headroom)
            ColorF::fromHex(0x9BBCEB),          // shadowTint (richer cool periwinkle-ice crevice tint — carves fluff tufts!)
            ColorF::fromHex(0xBCCAE0, 0.72f),   // outerOutline
            ColorF::fromHex(0xD2E2F5),          // rim
            ColorF::fromHex(0xFAE0E7),          // innerEar (delicate pale blush inside thick white ears)
            ColorF{0, 0, 0, 0},
            ColorF{0, 0, 0, 0},
            ColorF::fromHex(0x282934),          // lid
            ColorF::fromHex(0x4DA6F6),          // accentColor (sky-blue collar)
            ColorF::fromHex(0xFF94AC),          // fxColor
            23.2f, 26.4f, 47.2f,                // athletic sled-dog stance
            -16.5f, 13.0f, 24.0f,               // pelvisZ, chestZ, headZ
            11.4f, 10.6f, 10.8f, 1.00f,         // legBoneLen, frontLegX, rearLegX, bodyRadiusScale
            4.4f, 8.4f, 10.0f, 5.6f, 8.5f, 0.55f,// thick plush furry legs + feathered trousers
            DogEarKind::FluffyUpright,
            DogTailKind::PlumeCurl,
            12, 45.0f, 6.6f, 10.0f, 6.6f,       // extra-lush billowing cloud plume tail
            1.16f, 2.42f, 5.2f, 0.34f,
            {   // sculpt — broad heart-shaped cloud cheeks framing a smooth smiling wedge face + lion-mane ruff
                {23.8f, 20.4f, 20.4f},          // craniumR
                {0.0f, -4.5f, 16.6f},           // snoutOffset (proud Nordic Spitz wedge)
                {10.6f, 8.2f, 13.0f},           // snoutR
                0.04f,                          // snoutPitch
                0.66f, 0.74f, 4.6f,             // snoutTaperX, snoutTaperY, snoutRoundness
                {15.2f, -5.6f, 0.2f},           // cheekOffset (broad plush lower cheek clouds)
                {10.8f, 8.6f, 8.6f},            // cheekR
                3.8f, 2.6f,                     // skullBlendK, earMelt (plush ear base)
                {0.0f, -3.8f, 5.8f}, 13.4f, 11.0f, 10.6f, 0.0f,
                0.56f, 1.05f, 0.42f, 0.16f,     // bodyFurAmp, ruffTailFurAmp, furFreq, furVelvet (no white washout)
                {16.4f, -1.2f, -2.2f}, 7.4f,    // upperCheekOffset, upperCheekR
                0.56f,                          // earScoopScale (subtle shallow inner-ear blush)
                {9.4f, -6.2f, 4.4f}, 10.0f,     // maneLowOffset, maneLowR
                1.6f                            // collarRadiusPad (crisp sky-blue collar clearance)
            },
            {   // face — warm kohl-lined dark almond eyes & unmistakable upturned Sammy Smile
                0.41f, 0.18f, 4.7f, 4.1f, 0.14f, 0.34f, 0.94f,
                ColorF::fromHex(0x16141C),
                ColorF::fromHex(0x1E1D28), 1.30f,
                DogIrisMode::Solid, ColorF{}, ColorF{}, 0.62f, 1.0f,
                DogBrowKind::None, ColorF{}, 0.0f, 0.0f, 0.0f, 0.0f,
                0.22f, 3.5f, 2.3f, DogNoseShape::PlushHeart, ColorF::fromHex(0x18171F),
                -0.20f, 7.4f, 1.10f, 2.85f, 1.70f, true, ColorF::fromHex(0x1F1D28), 1.0f,
                ColorF::fromHex(0xFFA8BC, 0.32f), 0.64f, -0.05f, 3.9f, 2.0f
            },
            {   // marking
                DogFaceMaskKind::None, ColorF::fromHex(0xFFFFFF), 1.0f,
                false, 0.0f, 0.0f, false, false, false
            },
            {   // accessory — sky-blue collar + golden bell
                DogAccessoryKind::CollarBell,
                ColorF::fromHex(0x4DA6F6),
                ColorF::fromHex(0xFFD054),
                ColorF::fromHex(0xBFE3FF)
            }
        },
        // 1: Shiba — russet-red coat, squishy mochi cheeks, tapering fox snout, emerald Japanese bandana
        {
            "柴犬 · 卷尾阿柴",
            ColorF::fromHex(0xDC7A2C),          // fur (warm toasted russet)
            ColorF::fromHex(0x9F4F18),          // shadowTint
            ColorF{0, 0, 0, 0},
            ColorF::fromHex(0x9E4D12),
            ColorF::fromHex(0xF6DFC2),          // innerEar (warm cream)
            ColorF{0, 0, 0, 0},
            ColorF{0, 0, 0, 0},
            ColorF::fromHex(0x361E10),
            ColorF::fromHex(0x2D8F5A),          // accentColor (Japanese bandana green)
            ColorF::fromHex(0xFF7F7F),
            22.2f, 25.2f, 45.2f,
            -15.5f, 12.5f, 23.5f,
            10.8f, 10.5f, 10.8f, 1.00f,
            4.4f, 7.2f, 8.4f, 5.1f, 8.5f, 0.0f,
            DogEarKind::PointedUpright,
            DogTailKind::DonutCurl,
            12, 37.5f, 4.9f, 5.6f, 4.0f,
            1.10f, 3.40f, 5.8f, 0.28f,
            {   // sculpt — fox wedge snout + squishy mochi cheeks
                {23.4f, 19.2f, 20.0f},
                {0.0f, -4.6f, 15.2f},
                {9.8f, 8.2f, 12.2f},
                0.05f,
                0.60f, 0.68f, 4.2f,
                {15.4f, -5.6f, 3.6f},
                {11.0f, 8.6f, 9.4f},
                3.8f, 1.9f,
                {0.0f, 1.0f, 4.4f}, 11.8f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.40f, 0.04f,       // sleek short plush coat
                {0.0f, 0.0f, 0.0f}, 0.0f, 1.0f,
                {0.0f, 0.0f, 0.0f}, 0.0f, 0.0f
            },
            {   // face
                0.42f, 0.17f, 4.7f, 3.8f, 0.24f, 0.42f, 0.88f,
                ColorF::fromHex(0x1E130D),
                ColorF::fromHex(0x361E10), 1.15f,
                DogIrisMode::Solid, ColorF{}, ColorF{}, 0.60f, 0.90f,
                DogBrowKind::MaroDots, ColorF::fromHex(0xFFF3DC), 0.33f, 0.48f, 3.3f, 1.9f,
                0.24f, 2.9f, 1.9f, DogNoseShape::FoxShield, ColorF::fromHex(0x1C1513),
                -0.19f, 5.2f, 1.35f, 1.40f, 1.35f, false, ColorF::fromHex(0x432412), 0.95f,
                ColorF::fromHex(0xFF9482, 0.22f), 0.66f, -0.09f, 3.5f, 1.9f
            },
            {   // marking
                DogFaceMaskKind::ShibaUrajiroM, ColorF::fromHex(0xFFF3DC), 1.0f,
                true, 9.8f, 10.6f, false, false, false
            },
            {   // accessory — classic emerald Japanese bandana with cream karakusa dots
                DogAccessoryKind::Bandana,
                ColorF::fromHex(0x2D8F5A),
                ColorF::fromHex(0xFFF4DC),
                ColorF::fromHex(0xFFF4DC)
            }
        },
        // 2: Golden Retriever — honey-gold plush retriever, broad soft-square muzzle, velvet floppy ears, crimson bandana
        {
            "金毛 · 暖阳大金毛",
            ColorF::fromHex(0xF2C264),          // fur (sunlit honey gold)
            ColorF::fromHex(0xBE7E2A),          // shadowTint (warm caramel bounce)
            ColorF{0, 0, 0, 0},
            ColorF::fromHex(0xBE8328),
            ColorF{0, 0, 0, 0},
            ColorF::fromHex(0xCC862A),          // floppyEarFill (rich velvety amber-gold)
            ColorF::fromHex(0x9C6018),
            ColorF::fromHex(0x4E2E14),
            ColorF::fromHex(0xD94B43),          // accentColor (crimson bandana)
            ColorF::fromHex(0xFFAD5A),
            23.0f, 26.2f, 46.8f,
            -16.0f, 13.0f, 24.0f,
            11.2f, 10.6f, 11.0f, 1.05f,
            4.4f, 7.5f, 8.7f, 5.3f, 8.5f, 0.60f,
            DogEarKind::FloppyDrop,
            DogTailKind::FeatheredWag,
            12, 48.0f, 5.0f, 8.4f, 3.4f,
            0.44f, 0.88f, 6.4f, 0.52f,
            {   // sculpt — broad friendly square-rounded retriever snout, zero cheek puffs
                {23.0f, 20.2f, 21.0f},
                {0.0f, -4.8f, 16.4f},
                {11.8f, 9.0f, 12.8f},
                0.05f,
                0.80f, 0.80f, 5.4f,
                {0.0f, 0.0f, 0.0f},
                {0.0f, 0.0f, 0.0f},
                4.2f, 1.3f,
                {0.0f, 1.2f, 4.5f}, 14.0f, 0.0f, 0.0f, 0.0f,
                0.14f, 0.62f, 0.36f, 0.18f,     // medium silky feathered coat
                {0.0f, 0.0f, 0.0f}, 0.0f, 1.0f,
                {0.0f, 0.0f, 0.0f}, 0.0f, 0.0f
            },
            {   // face
                0.42f, 0.19f, 5.4f, 5.3f, -0.09f, 0.06f, 0.98f,
                ColorF::fromHex(0x24140A),
                ColorF{0, 0, 0, 0}, 0.0f,
                DogIrisMode::LowerCrescent, ColorF{}, ColorF::fromHex(0xC27726, 0.92f), 0.62f, 1.10f,
                DogBrowKind::GentleArc, ColorF::fromHex(0xA6681B, 0.90f), 0.34f, 0.47f, 2.6f, 1.2f,
                0.22f, 3.8f, 2.4f, DogNoseShape::RetrieverBroad, ColorF::fromHex(0x241814),
                -0.19f, 6.8f, 1.95f, 1.15f, 1.35f, false, ColorF::fromHex(0x5C3516), 1.12f,
                ColorF::fromHex(0xFF9E8A, 0.22f), 0.64f, -0.08f, 3.6f, 1.9f
            },
            {   // marking
                DogFaceMaskKind::GoldenSoftMuzzle, ColorF::fromHex(0xFDF3D6), 0.52f,
                true, 10.6f, 11.8f, false, false, false
            },
            {   // accessory — warm crimson bandana with cream border trim
                DogAccessoryKind::Bandana,
                ColorF::fromHex(0xD94B43),
                ColorF::fromHex(0xFFF3DE),
                ColorF::fromHex(0xFFD6CE)
            }
        },
        // 3: Corgi — Pembroke loaf body, giant radar ears, white T-blaze & peach butt, berry-coral bowtie collar
        {
            "柯基 · 短腿小柯基",
            ColorF::fromHex(0xE89640),          // fur (sunny apricot-fawn)
            ColorF::fromHex(0xB56322),          // shadowTint
            ColorF::fromHex(0xC79E7C, 0.35f),
            ColorF::fromHex(0xB46220),
            ColorF::fromHex(0xF9BCC8),          // innerEar (candy-peach pink)
            ColorF{0, 0, 0, 0},
            ColorF{0, 0, 0, 0},
            ColorF::fromHex(0x462814),
            ColorF::fromHex(0xE85A78),          // accentColor (berry-coral collar)
            ColorF::fromHex(0xFF8CA4),
            16.2f, 19.2f, 39.2f,
            -19.0f, 15.2f, 25.5f,
            8.0f, 10.8f, 11.2f, 1.03f,
            3.8f, 6.8f, 7.8f, 4.9f, 6.0f, 0.35f,
            DogEarKind::CorgiRadar,
            DogTailKind::BobtailNub,
            4, 9.5f, 5.6f, 6.4f, 5.4f,
            0.58f, 0.22f, 11.5f, 0.55f,
            {   // sculpt — wide-cheeked loaf + cute tapered button snout + big peach-butt puffs
                {23.2f, 19.0f, 20.0f},
                {0.0f, -4.5f, 15.0f},
                {10.2f, 8.2f, 12.0f},
                0.05f,
                0.68f, 0.72f, 4.4f,
                {14.0f, -5.2f, 3.4f},
                {9.2f, 7.6f, 8.6f},
                3.8f, 2.0f,
                {0.0f, 1.0f, 4.6f}, 12.0f, 7.5f, 9.8f, 10.8f,
                0.0f, 0.24f, 0.46f, 0.08f,      // smooth loaf with subtle chest/rump fluff
                {0.0f, 0.0f, 0.0f}, 0.0f, 1.0f,
                {0.0f, 0.0f, 0.0f}, 0.0f, 0.0f
            },
            {   // face
                0.45f, 0.17f, 5.3f, 5.4f, 0.03f, 0.08f, 1.0f,
                ColorF::fromHex(0x1B120E),
                ColorF{0, 0, 0, 0}, 0.0f,
                DogIrisMode::LowerCrescent, ColorF{}, ColorF::fromHex(0x6E3F1E, 0.55f), 0.62f, 1.18f,
                DogBrowKind::None, ColorF{}, 0.0f, 0.0f, 0.0f, 0.0f,
                0.22f, 3.1f, 2.0f, DogNoseShape::CorgiButton, ColorF::fromHex(0x1A1412),
                -0.18f, 5.9f, 1.55f, 1.75f, 1.32f, false, ColorF::fromHex(0x4A2814), 1.0f,
                ColorF::fromHex(0xFF96AD, 0.30f), 0.64f, -0.08f, 3.9f, 2.0f
            },
            {   // marking
                DogFaceMaskKind::CorgiBlazeWrap, ColorF::fromHex(0xFFFFFF), 1.0f,
                true, 13.8f, 10.8f, true, true, false
            },
            {   // accessory — berry-coral collar + 3D golden mini bowtie
                DogAccessoryKind::BowtieCollar,
                ColorF::fromHex(0xE85A78),
                ColorF::fromHex(0xFFD86B),
                ColorF::fromHex(0xFFF1C2)
            }
        },
        // 4: Husky — deep charcoal-slate sled dog, crisp trident mask, glacier-blue eyes, teal collar + gold tag
        {
            "哈士奇 · 冰蓝二哈",
            ColorF::fromHex(0x3A4456),          // fur (cool charcoal-slate)
            ColorF::fromHex(0x222A38),          // shadowTint
            ColorF{0, 0, 0, 0},
            ColorF::fromHex(0x252B36),
            ColorF::fromHex(0xDFC2CC),          // innerEar (muted pale rose-grey)
            ColorF{0, 0, 0, 0},
            ColorF{0, 0, 0, 0},
            ColorF::fromHex(0x1B202C),
            ColorF::fromHex(0x22A5D8),          // accentColor (arctic glacier-teal collar)
            ColorF::fromHex(0x6FD8FF),
            23.2f, 26.2f, 47.0f,
            -16.2f, 13.0f, 24.0f,
            11.4f, 10.5f, 10.8f, 1.00f,
            4.4f, 7.2f, 8.4f, 5.2f, 8.5f, 0.40f,
            DogEarKind::WolfHighUpright,
            DogTailKind::SickleBrush,
            12, 44.0f, 5.2f, 6.5f, 4.2f,
            0.72f, 1.45f, 5.4f, 0.34f,
            {   // sculpt — sleek wolf wedge snout & close high ears
                {22.6f, 20.0f, 20.6f},
                {0.0f, -4.4f, 16.0f},
                {10.0f, 8.4f, 12.8f},
                0.05f,
                0.62f, 0.70f, 4.3f,
                {13.8f, -5.0f, 2.0f},
                {9.0f, 7.8f, 8.6f},
                3.6f, 1.7f,
                {0.0f, 1.2f, 4.4f}, 11.4f, 0.0f, 0.0f, 0.0f,
                0.12f, 0.42f, 0.44f, 0.14f,     // medium dense sled-dog double coat
                {0.0f, 0.0f, 0.0f}, 0.0f, 0.92f,
                {0.0f, 0.0f, 0.0f}, 0.0f, 0.0f
            },
            {   // face — two-tone glacier-blue almond eyes + 68% dilated dark pupil
                0.43f, 0.18f, 5.1f, 4.4f, 0.16f, 0.32f, 0.92f,
                ColorF::fromHex(0x141A26),
                ColorF::fromHex(0x1B202C), 1.15f,
                DogIrisMode::FullRing, ColorF::fromHex(0x1F7ED4), ColorF::fromHex(0x6CD8FF), 0.68f, 0.98f,
                DogBrowKind::CoolSlant, ColorF::fromHex(0x252B36), 0.33f, 0.50f, 2.8f, 0.0f,
                0.23f, 3.3f, 2.2f, DogNoseShape::WolfDiamond, ColorF::fromHex(0x1C1E26),
                -0.18f, 5.8f, 1.35f, 1.40f, 1.35f, false, ColorF::fromHex(0x29303E), 1.0f,
                ColorF{0, 0, 0, 0}, 0.0f, 0.0f, 0.0f, 0.0f
            },
            {   // marking
                DogFaceMaskKind::HuskyTridentMask, ColorF::fromHex(0xF8FBFF), 1.0f,
                true, 10.2f, 11.4f, true, false, true
            },
            {   // accessory — glacier-teal collar + gold expedition tag
                DogAccessoryKind::ExpeditionTag,
                ColorF::fromHex(0x22A5D8),
                ColorF::fromHex(0xF6CA58),
                ColorF::fromHex(0xB8EEFF)
            }
        }
    }};
    const int idx = std::clamp(static_cast<int>(breed), 0, static_cast<int>(DogBreed::Count) - 1);
    return kSpecs[static_cast<size_t>(idx)];
}

} // namespace ac
