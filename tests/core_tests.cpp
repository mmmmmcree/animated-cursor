#include "core/ani_loader.h"
#include "core/app_controller.h"
#include "core/canvas2d.h"
#include "core/chase_physics.h"
#include "core/config_store.h"
#include "core/cursor_sprites.h"
#include "core/cursor_visibility.h"
#include "core/gesture_tracker.h"
#include "core/hot_reload.h"
#include "core/math_utils.h"
#include "core/sdf_rig.h"
#include "core/theme_registry.h"
#include "core/types.h"
#include "gpu/gpu_device.h"
#include "platform/platform.h"
#include "themes/agents/agent_theme.h"
#include "themes/cat/cat_theme.h"
#include "themes/dog/dog_theme.h"
#include "core/gltf_loader.h"
#include "themes/humanoid/humanoid_cosplay.h"
#include "themes/model3d/model3d_theme.h"
#include "themes/register_themes.h"
#include "themes/toothless/toothless_theme.h"
#include "ui/settings_panel.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <queue>

using namespace ac;

namespace {

int g_failures = 0;
constexpr int kLegacyDeepSeekStickerVariant = 1;
constexpr int kStaticDeepSeekVariant = 2;

void drawCandidateBadgeLocal(Canvas2D& canvas, Vec2 topLeft, char tag, ColorF accent) {
    (void)tag;
    canvas.fillRoundedRect({topLeft.x - 10.0f, topLeft.y - 10.0f, topLeft.x + 10.0f, topLeft.y + 10.0f}, 6.0f, 6.0f, ColorF{1, 1, 1, 0.92f});
    canvas.fillRoundedRect({topLeft.x - 8.0f, topLeft.y - 8.0f, topLeft.x + 8.0f, topLeft.y + 8.0f}, 5.0f, 5.0f, accent);
}

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] line " << line << ": " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT(expr) check((expr), #expr, __LINE__)

#include "glb_sampler_tests.h"

uint8_t pixelAlpha(const SpriteFrame& f, int x, int y) {
    if (x < 0 || y < 0 || x >= f.width || y >= f.height) return 0;
    return f.pbgra[(static_cast<size_t>(y) * f.width + x) * 4 + 3];
}

void fillBackdrop(Canvas2D& c, ColorF col) {
    Path2D rect;
    rect.addRoundedRect({0, 0, static_cast<float>(c.width()), static_cast<float>(c.height())}, 0.0f);
    c.fillPath(rect, col);
}

void testSprings() {
    Spring1D s(0.0f, 240.0f, 20.0f);
    for (int i = 0; i < 120; ++i) s.step(100.0f, 1.0 / 120.0);
    EXPECT(std::abs(s.value - 100.0f) < 1.0f);
    s.step(50.0f, 5.0);
    EXPECT(std::isfinite(s.value) && std::isfinite(s.velocity));

    Spring2D s2(Vec2{0, 0}, 260.0f, 22.0f);
    for (int i = 0; i < 180; ++i) s2.step(Vec2{300.0f, -150.0f}, 1.0 / 120.0);
    EXPECT(length2(s2.position() - Vec2{300.0f, -150.0f}) < 1.5f);
    std::cout << "[PASS] testSprings\n";
}

void testCanvas2DVector() {
    Canvas2D c(128, 128);
    Path2D circle;
    circle.addCircle({64, 64}, 36, 32);
    c.fillPathLinear(circle, {{64, 28}, {64, 100}, ColorF::fromHex(0xFF9EBB), ColorF::fromHex(0x5BE3FF)});
    c.pushClip(circle);
    Path2D rect;
    rect.addRoundedRect({0, 0, 128, 64}, 0);
    c.fillPath(rect, ColorF{1, 1, 1, 0.35f});
    c.popClip();
    // Outside circle must stay fully transparent!
    EXPECT(c.data()[(10 * 128 + 10) * 4 + 3] == 0);
    EXPECT(c.data()[(64 * 128 + 64) * 4 + 3] > 240);

    auto dot = Canvas2D::renderAccentDotPixels(32, ColorF::fromHex(0xFF455E));
    EXPECT(dot[(16 * 32 + 16) * 4 + 3] == 255);
    EXPECT(dot[3] == 0);
    std::cout << "[PASS] testCanvas2DVector\n";
}

void testSparseSpriteBounds() {
    // Off-centre tail in a full-size canvas with odd dimensions and mip filtering.
    constexpr int w = 157, h = 191;
    std::vector<uint8_t> pixels(w * h * 4);
    for (int y = 122; y < 176; ++y) {
        for (int x = 107; x < 155; ++x) {
            const size_t i = (y * w + x) * 4;
            pixels[i] = pixels[i + 3] = 255;
        }
    }
    SpriteSurfaceMap sparse;
    sparse.buildFromPbgra(w, h, pixels.data());
    EXPECT(sparse.colorUv.left > 0.5f && sparse.colorUv.top > 0.5f);
    SpriteSurfaceMap full = sparse;
    full.colorUv = {0, 0, 1, 1};
    SpriteMipChain chain;
    chain.build(w, h, std::move(pixels));
    const SpriteRowWarp rows[] = {{-4.0f, 1.05f}, {6.0f, 0.95f}};
    for (int mode = 0; mode <= 2; ++mode) {
        for (const auto& mip : chain.levels) {
            auto render = [&](const SpriteSurfaceMap& surface) {
                Canvas2D c(256, 256);
                c.setTransform(Mat2D::multiply(Mat2D::translate(128, 128), Mat2D::rotate(-0.24f)));
                SpriteBlitOptions opts;
                opts.rowWarps = rows;
                opts.rowWarpCount = 2;
                opts.volumetric.surface = &surface;
                opts.volumetric.bodyMode = float(mode);
                opts.volumetric.bodyWidthPad = mode == 0 ? 1.0f : (mode == 1 ? 1.18f : 1.28f);
                opts.volumetric.bodyYawRad = -0.52f;
                opts.volumetric.bodyPitchRad = 0.3f;
                opts.volumetric.parallaxStrength = 0.25f;
                c.drawPbgraBlit(mip.pbgra.data(), mip.width, mip.height, {-90, -96, 90, 96}, opts);
                return c;
            };
            const auto a = render(sparse), b = render(full);
            int maxAlphaError = 0;
            for (size_t i = 3; i < a.byteSize(); i += 4) {
                maxAlphaError = std::max(maxAlphaError, std::abs(int(a.data()[i]) - int(b.data()[i])));
            }
            EXPECT(maxAlphaError <= 2);
        }
    }
    std::cout << "[PASS] testSparseSpriteBounds\n";
}

void testGestureTracker() {
    // Hard shake: fast wide back-and-forth
    GestureTracker hard;
    double t = 0.0;
    bool gotHard = false;
    for (int i = 0; i < 6; ++i) {
        float x = (i % 2 == 0) ? 100.0f : 280.0f;
        for (int s = 0; s <= 4; ++s) {
            float px = lerpf((i % 2 == 0) ? 280.0f : 100.0f, x, static_cast<float>(s) / 4.0f);
            t += 22.0;
            if (hard.add({px, 200.0f}, t)) {
                if (hard.read(t).kind == GestureKind::HardShake) gotHard = true;
            }
        }
    }
    EXPECT(gotHard);

    // Soft pet: slow localized back-and-forth
    GestureTracker soft;
    t = 0.0;
    bool gotSoft = false;
    for (int i = 0; i < 6; ++i) {
        float x = (i % 2 == 0) ? 100.0f : 152.0f;
        for (int s = 0; s <= 6; ++s) {
            float px = lerpf((i % 2 == 0) ? 152.0f : 100.0f, x, static_cast<float>(s) / 6.0f);
            t += 36.0;
            if (soft.add({px, 200.0f}, t)) {
                if (soft.read(t).kind == GestureKind::SoftPet) gotSoft = true;
            }
        }
    }
    EXPECT(gotSoft);
    std::cout << "[PASS] testGestureTracker\n";
}

void testSdfRig() {
    SdfRigEngine sdf;
    sdf.clear();
    int a = sdf.addSphere(kPartBody, {0, 15, 0}, 14.0f, 0.0f, true);
    int b = sdf.addSphere(kPartBody, {0, 15, 16}, 12.0f, 0.0f, true);
    sdf.addPartGroup(kPartBody, a, b, 0);
    sdf.computeSupport(2);
    sdf.buildField(1.0f, 2, 0.0f, 0.0f, 15.0f, 0.0f, 2.0f, {0, 0}, {0, 0}, a, false);
    Path2D out;
    sdf.extractContours(sdf.combinedField(), 0.0f, 2, out);
    EXPECT(!out.empty());
    std::cout << "[PASS] testSdfRig\n";
}

uint64_t hashBytes(const std::vector<uint8_t>& buf) {
    uint64_t h = 14695981039346656037ULL;
    for (uint8_t b : buf) { h ^= b; h *= 1099511628211ULL; }
    return h;
}

void testChasePhysics() {
    ChaseProfile prof = ChaseProfile::cat();
    RectI mon{0, 0, 1920, 1080};

    // 1. Short/medium 240 px move: sprints/walks cleanly with ZERO jumps!
    {
        ChaseController cc(prof);
        cc.reset({300.0f, 500.0f}, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        bool sawAir = false;
        for (int i = 0; i < 120; ++i) {
            ChaseInput in{};
            in.cursorPos = {540.0f, 500.0f};
            in.cursorDelta = (i == 0) ? Vec2{240.0f, 0.0f} : Vec2{0.0f, 0.0f};
            in.cursorSpeed = (i == 0) ? 1400.0f : 0.0f;
            in.monitorRect = mon;
            ChaseOutput o = cc.step(in, 1.0f / 60.0f);
            if (o.state == ChaseState::PounceAir) sawAir = true;
        }
        EXPECT(!sawAir);
    }

    // 2. Long 900 px flick-and-stop: sprints hard into strike range, then EXACTLY ONE clean leap!
    ChaseController cc(prof);
    cc.reset({300.0f, 500.0f}, mon, 1.0f, 1.0f, {0.0f, 0.0f});
    bool sawRun = false, sawPrep = false, sawAir = false, sawLand = false;
    bool sawFacingRight = false;
    int pounceCount = 0;
    float maxAirHeight = 0.0f;
    float maxRunSpeed = 0.0f;
    for (int i = 0; i < 150; ++i) {
        ChaseInput in{};
        in.cursorPos = {1200.0f, 500.0f};
        in.cursorDelta = (i == 0) ? Vec2{900.0f, 0.0f} : Vec2{0.0f, 0.0f};
        in.cursorSpeed = (i == 0) ? 2700.0f : 0.0f;
        in.monitorRect = mon;
        ChaseOutput o = cc.step(in, 1.0f / 60.0f);
        if (i == 0) EXPECT(o.position.x < 400.0f);
        if (o.state == ChaseState::AccelerateRun) {
            sawRun = true;
            maxRunSpeed = std::max(maxRunSpeed, o.speed);
        }
        if (o.state == ChaseState::PouncePrep) sawPrep = true;
        if (o.justLaunchedAir) ++pounceCount;
        if (o.state == ChaseState::PounceAir) {
            sawAir = true;
            maxAirHeight = std::max(maxAirHeight, o.airHeight);
        }
        if (o.state == ChaseState::PounceLand) sawLand = true;
        if (o.facingX > 0.5f && std::sin(o.facingYaw3D) > 0.7f) sawFacingRight = true;
    }
    EXPECT(sawRun && sawPrep && sawAir && sawLand);
    EXPECT(pounceCount == 1);
    EXPECT(maxAirHeight > 20.0f);
    EXPECT(maxRunSpeed <= prof.runSpeed * 1.08f);
    EXPECT(sawFacingRight);

    // 3. Flick left: faces left cleanly!
    bool sawFacingLeft = false;
    for (int i = 0; i < 60; ++i) {
        ChaseInput in{};
        in.cursorPos = {300.0f, 500.0f};
        in.cursorDelta = (i == 0) ? Vec2{-900.0f, 0.0f} : Vec2{0.0f, 0.0f};
        in.cursorSpeed = (i == 0) ? 2700.0f : 0.0f;
        in.monitorRect = mon;
        ChaseOutput o = cc.step(in, 1.0f / 60.0f);
        if (o.facingX < -0.5f && std::sin(o.facingYaw3D) < -0.7f) sawFacingLeft = true;
    }
    EXPECT(sawFacingLeft);

    // 4. Rest homing: settles cleanly at bottom-right of cursor facing restYaw3D!
    ChaseOutput last{};
    for (int i = 0; i < 180; ++i) {
        ChaseInput in{};
        in.cursorPos = {600.0f, 500.0f};
        in.quietSeconds = static_cast<double>(i) / 60.0;
        in.monitorRect = mon;
        last = cc.step(in, 1.0f / 60.0f);
    }
    EXPECT(last.position.x > 630.0f && last.position.y > 530.0f);
    EXPECT(last.state == ChaseState::Idle);
    EXPECT(last.atHome);
    EXPECT(std::abs(angleWrap(last.facingYaw3D - prof.restYaw3D)) < 0.25f);

    // 5. Bottom-right monitor edge avoidance
    for (int i = 0; i < 150; ++i) {
        ChaseInput in{};
        in.cursorPos = {1910.0f, 1070.0f};
        in.quietSeconds = static_cast<double>(i) / 60.0;
        in.monitorRect = mon;
        last = cc.step(in, 1.0f / 60.0f);
    }
    EXPECT(last.position.x >= 0.0f && last.position.x <= 1920.0f);
    EXPECT(last.position.y >= 0.0f && last.position.y <= 1080.0f);

    // 6. Strict Cursor-Focus Avoidance (Anya & Cat):
    //    - diagonal top-left -> bottom-right
    //    - diagonal top-right -> bottom-left
    //    - long 650px top-left -> bottom-right flick-and-stop pounce!
    auto verifyDetour = [&](const ChaseProfile& dp, Vec2 startCursor, Vec2 endCursor, float flickSpd) {
        ChaseController dcc(dp);
        dcc.reset(startCursor, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        float minNd = 99.0f;
        ChaseOutput dOut{};
        for (int i = 0; i < 200; ++i) {
            ChaseInput in{};
            in.cursorPos = endCursor;
            in.cursorDelta = (i == 0) ? (endCursor - startCursor) : Vec2{0.0f, 0.0f};
            in.cursorSpeed = (i == 0) ? flickSpd : 0.0f;
            in.quietSeconds = static_cast<double>(i) / 60.0;
            in.monitorRect = mon;
            dOut = dcc.step(in, 1.0f / 60.0f);
            float nd = std::hypot((dOut.position.x - endCursor.x) / dp.focusAvoidRadiusX,
                                  (dOut.position.y + dp.bodyCenterOffsetY - endCursor.y) / dp.focusAvoidRadiusY);
            minNd = std::min(minNd, nd);
        }
        EXPECT(minNd >= 0.94f);
        return dOut;
    };
    verifyDetour(ChaseProfile::anya(), {280.0f, 280.0f}, {500.0f, 500.0f}, 900.0f);
    verifyDetour(ChaseProfile::anya(), {720.0f, 280.0f}, {500.0f, 500.0f}, 900.0f);
    verifyDetour(ChaseProfile::anya(), {40.0f, 40.0f}, {500.0f, 500.0f}, 2400.0f);
    verifyDetour(ChaseProfile::cat(), {280.0f, 280.0f}, {500.0f, 500.0f}, 900.0f);
    verifyDetour(ChaseProfile::cat(), {720.0f, 280.0f}, {500.0f, 500.0f}, 900.0f);
    verifyDetour(ChaseProfile::cat(), {40.0f, 40.0f}, {500.0f, 500.0f}, 2400.0f);

    // Also verify active dodge when cursor lands directly on body center (both idle & dragging)
    {
        ChaseProfile ap = ChaseProfile::anya();
        ChaseController anyaCC(ap);
        anyaCC.reset({298.0f, 338.0f}, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        ChaseOutput ao = anyaCC.lastOutput();
        Vec2 trapCursor{ao.position.x, ao.position.y + ap.bodyCenterOffsetY};
        for (int i = 0; i < 80; ++i) {
            ChaseInput in{};
            in.cursorPos = trapCursor;
            in.cursorDelta = (i == 0) ? Vec2{120.0f, 0.0f} : Vec2{0.0f, 0.0f};
            in.monitorRect = mon;
            ao = anyaCC.step(in, 1.0f / 60.0f);
        }
        float finalNd = std::hypot((ao.position.x - trapCursor.x) / ap.focusAvoidRadiusX,
                                   (ao.position.y + ap.bodyCenterOffsetY - trapCursor.y) / ap.focusAvoidRadiusY);
        EXPECT(finalNd >= 0.94f);
    }

    // 7. Zero-occlusion bottom-right drag prop helper (+ corner flip)
    {
        Vec2 pMid = computeDragPropPos({500.0f, 500.0f}, mon, 1.0f, 1.0f, 26.0f);
        EXPECT(pMid.x > 520.0f && pMid.y > 520.0f);
        Vec2 pCor = computeDragPropPos({1910.0f, 1070.0f}, mon, 1.0f, 1.0f, 26.0f);
        EXPECT(pCor.x < 1900.0f && pCor.y < 1060.0f);
    }
    std::cout << "[PASS] testChasePhysics\n";
}

void testChaseSCurveAndLongDistance() {
    ChaseProfile prof = ChaseProfile::cat();
    RectI mon{0, 0, 2560, 1440};

    // 1. S-curve speed profile (slow -> fast -> slow) on a 500px chase with allowPounce=false
    {
        ChaseController cc(prof);
        cc.reset({200.0f, 500.0f}, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        std::vector<float> speeds;
        float peak = 0.0f;
        int peakIdx = 0;
        for (int i = 0; i < 120; ++i) {
            ChaseInput in{};
            in.cursorPos = {700.0f, 500.0f};
            in.cursorDelta = (i == 0) ? Vec2{500.0f, 0.0f} : Vec2{0.0f, 0.0f};
            in.cursorSpeed = (i == 0) ? 2000.0f : 0.0f;
            in.quietSeconds = static_cast<double>(i) / 60.0;
            in.monitorRect = mon;
            in.allowPounce = false;
            ChaseOutput o = cc.step(in, 1.0f / 60.0f);
            speeds.push_back(o.speed);
            if (o.speed > peak) { peak = o.speed; peakIdx = i; }
            if (i > 10 && o.state == ChaseState::Idle && o.atHome) break;
        }
        EXPECT(peak >= prof.runSpeed * 0.72f);
        EXPECT(speeds.size() >= 15);
        float earlySpeed = speeds[std::min<size_t>(2, speeds.size() - 1)];
        float lateSpeed = speeds[speeds.size() >= 4 ? speeds.size() - 3 : speeds.size() - 1];
        EXPECT(earlySpeed < peak * 0.50f);
        EXPECT(peakIdx > 2 && peakIdx < static_cast<int>(speeds.size()) - 2);
        EXPECT(lateSpeed < peak * 0.45f);
    }

    // 2. Long 1400px flick-and-stop: MUST NOT downgrade to Walk while far away,
    //    even after cursor stops past restSettleSec and after pounce!
    {
        ChaseController cc(prof);
        cc.reset({100.0f, 500.0f}, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        float peak = 0.0f;
        bool downgradedWhileFar = false;
        int settleFrame = -1;
        for (int i = 0; i < 180; ++i) {
            ChaseInput in{};
            in.cursorPos = {1500.0f, 500.0f};
            in.cursorDelta = (i == 0) ? Vec2{1400.0f, 0.0f} : Vec2{0.0f, 0.0f};
            in.cursorSpeed = (i == 0) ? 3500.0f : 0.0f;
            in.quietSeconds = static_cast<double>(i) / 60.0;
            in.monitorRect = mon;
            ChaseOutput o = cc.step(in, 1.0f / 60.0f);
            peak = std::max(peak, o.speed);
            float dist = length2(o.desiredTarget - o.position);
            if (o.state == ChaseState::Walk && dist > prof.runTriggerDist * 1.15f) {
                downgradedWhileFar = true;
            }
        if (i > 15 && o.state == ChaseState::Idle && o.atHome) {
            settleFrame = i;
            break;
        }
        }
        EXPECT(peak >= prof.runSpeed * 0.90f);
        EXPECT(!downgradedWhileFar);
        EXPECT(settleFrame > 0 && settleFrame <= 96); // <= 1.6s arrival!
    }
    std::cout << "[PASS] testChaseSCurveAndLongDistance\n";
}

void testCrossMonitorChase() {
    RectI mon1{0, 0, 1920, 1080};
    RectI mon2{1920, 0, 3840, 1080};

    // 1. Direct ChaseController seamless crossing with DPI change
    {
        ChaseProfile prof = ChaseProfile::cat();
        ChaseController cc(prof);
        cc.reset({1750.0f, 500.0f}, mon1, 1.0f, 1.0f, {0.0f, 0.0f});
        Vec2 prevPos = cc.lastOutput().position;
        cc.onMonitorSwitched(mon2, 1.5f);

        bool sawAcrossSeam = false;
        float maxStepOnFirst = 0.0f;
        int arriveFrame = -1;
        for (int i = 0; i < 120; ++i) {
            ChaseInput in{};
            in.cursorPos = {2200.0f, 520.0f};
            in.cursorDelta = (i == 0) ? Vec2{450.0f, 20.0f} : Vec2{0.0f, 0.0f};
            in.cursorSpeed = (i == 0) ? 1800.0f : 0.0f;
            in.quietSeconds = static_cast<double>(i) / 60.0;
            in.monitorRect = mon2;
            in.dpiScale = 1.5f;
            ChaseOutput o = cc.step(in, 1.0f / 60.0f);
            float stepDist = length2(o.position - prevPos);
            if (i == 0) maxStepOnFirst = stepDist;
            if (o.position.x > 1860.0f && o.position.x < 2000.0f && o.speed > 50.0f) {
                sawAcrossSeam = true;
            }
            prevPos = o.position;
        if (i > 10 && o.state == ChaseState::Idle && o.atHome && o.position.x > 2200.0f) {
            arriveFrame = i;
            break;
        }
        }
        EXPECT(maxStepOnFirst < 45.0f);
        EXPECT(sawAcrossSeam);
        EXPECT(arriveFrame > 0 && arriveFrame <= 84); // <= 1.4s arrival!
    }

    // 2. Cat and the legacy DeepSeek sticker must stay continuous across monitor switches.
    {
        ThemeRuntimeOptions ro{};
        ro.scale = 1.0f;
        ro.offset = {0.0f, 0.0f};
        CatTheme cat;
        cat.initialize(ro);
        cat.onMonitorChanged(mon1, 1.0f, {1780.0f, 500.0f});
        LayerRequest before = cat.characterLayerRequest();
        cat.onMonitorChanged(mon2, 1.5f, {2200.0f, 520.0f});
        InputSnapshot snap{};
        snap.cursorPos = {2200.0f, 520.0f};
        snap.delta = {420.0f, 20.0f};
        snap.speed = 1600.0f;
        snap.monitorRect = mon2;
        snap.dpiScale = 1.5f;
        snap.time = 0.02;
        cat.update(snap, 1.0 / 60.0);
        LayerRequest after = cat.characterLayerRequest();
        float beforeCenterX = before.screenX + before.width * 0.5f;
        float afterCenterX = after.screenX + after.width * 0.5f * 1.5f;
        EXPECT(std::abs(afterCenterX - beforeCenterX) < 120.0f);
        EXPECT(afterCenterX < 2050.0f);

        AgentTheme ds(AgentKind::DeepSeek);
        ro.variantIndex = kLegacyDeepSeekStickerVariant;
        ds.initialize(ro);
        ds.onMonitorChanged(mon1, 1.0f, {1780.0f, 500.0f});
        LayerRequest ab = ds.characterLayerRequest();
        ds.onMonitorChanged(mon2, 1.25f, {2220.0f, 520.0f});
        snap.dpiScale = 1.25f;
        ds.update(snap, 1.0 / 60.0);
        LayerRequest aa = ds.characterLayerRequest();
        float abCx = ab.screenX + ab.width * 0.5f;
        float aaCx = aa.screenX + aa.width * 0.5f * 1.25f;
        EXPECT(std::abs(aaCx - abCx) < 120.0f);
        EXPECT(aaCx < 2050.0f);
    }
    std::cout << "[PASS] testCrossMonitorChase\n";
}

void testDpiResponsiveSettingsAndCursor() {
    auto mLaptop = ui::computeSettingsWindowMetrics(1366, 728, 1.0f);
    EXPECT(mLaptop.clientHeight < 660 && mLaptop.fontSize >= 13.0f);

    auto m1080 = ui::computeSettingsWindowMetrics(1920, 1040, 1.0f);
    EXPECT(m1080.uiScale >= 0.95f && m1080.uiScale <= 1.05f);
    EXPECT(m1080.clientWidth >= 820 && m1080.clientWidth <= 900);
    EXPECT(m1080.fontSize >= 16.0f && m1080.fontSize <= 17.5f);

    auto m1440 = ui::computeSettingsWindowMetrics(2560, 1390, 1.25f);
    EXPECT(m1440.uiScale > 1.20f && m1440.fontSize > 19.5f);

    auto m4k200 = ui::computeSettingsWindowMetrics(3840, 2080, 2.0f);
    EXPECT(m4k200.uiScale >= 1.90f && m4k200.clientWidth > 1550 && m4k200.fontSize >= 31.0f);

    auto m4k100 = ui::computeSettingsWindowMetrics(3840, 2120, 1.0f);
    EXPECT(m4k100.uiScale > 1.30f && m4k100.fontSize > 21.0f);

    EXPECT(computeRecommendedCursorSize(1920, 1080, 1.0f, 32) == 32);
    EXPECT(computeRecommendedCursorSize(2560, 1440, 1.0f, 32) >= 36);
    EXPECT(computeRecommendedCursorSize(2560, 1440, 1.5f, 48) == 48);
    EXPECT(computeRecommendedCursorSize(3840, 2160, 1.0f, 32) >= 44);
    EXPECT(computeRecommendedCursorSize(3840, 2160, 2.0f, 64) == 64);
    EXPECT(computeRecommendedCursorSize(1920, 1080, 1.0f, 32, 0.5f) == 16);
    EXPECT(computeRecommendedCursorSize(1920, 1080, 1.0f, 32, 2.0f) == 64);
    EXPECT(computeRecommendedCursorSize(3840, 2160, 1.75f, 48, 1.0f) == 48);
    EXPECT(computeRecommendedCursorSize(3840, 2160, 1.75f, 48, 1.5f) == 72);

    for (int sz : {32, 48, 64, 96}) {
        CursorSprite spr = renderSemanticCursorSprite(
            SystemCursorSlot::Hand, PointerMode::MiniArrow, sz, ColorF::fromHex(0xFF8FAB));
        EXPECT(spr.size == sz);
        EXPECT(spr.pbgra.size() == static_cast<size_t>(sz) * sz * 4u);
    }

    AppConfig freshCfg;
    EXPECT(freshCfg.pointerMode == PointerMode::MiniArrow);
    EXPECT(freshCfg.gpuRendering == true);
    EXPECT(freshCfg.bodyType == BodyType::Chibi);
    EXPECT(std::abs(freshCfg.sizeScale - 1.0f) < 0.001f);

    ControllerOptions cOpts{};
    cOpts.pngDecoder = platform::decodePngBytes;
    cOpts.registerThemesFn = registerAllThemes;
    AppController ctrl;
    EXPECT(ctrl.init(cOpts));
    ctrl.setGpuHardwareInfo(true, "Test GPU");
    ctrl.setGpuBackendActive(true, "D3D12");
    ctrl.setNativeCursorBaselinePx(48);
    EXPECT(std::abs(ctrl.effectiveThemeScale() - (48.0f * 2.30f / 84.0f)) < 0.02f);
    ctrl.setScale(0.30f);
    EXPECT(std::abs(ctrl.config().sizeScale - 0.30f) < 0.01f);
    ctrl.setScale(3.50f);
    EXPECT(std::abs(ctrl.config().sizeScale - 3.50f) < 0.01f);
    ctrl.setScale(2.0f);
    EXPECT(std::abs(ctrl.effectiveThemeScale() - std::min(4.50f, 2.0f * 48.0f * 2.30f / 84.0f)) < 0.03f);
    ctrl.setPointerScale(1.5f);
    EXPECT(std::abs(ctrl.config().pointerScale - 1.5f) < 0.01f);
    ctrl.resetDefaults();
    EXPECT(std::abs(ctrl.config().pointerScale - 1.0f) < 0.01f);
    EXPECT(ctrl.config().pointerMode == PointerMode::MiniArrow);
    EXPECT(ctrl.config().gpuRendering == true);
    EXPECT(ctrl.config().bodyType == BodyType::Chibi);
    ctrl.setNativeCursorBaselinePx(0);
    ui::SettingsPanel panel;
    EXPECT(panel.init(860, 840, 1.0f));
    panel.setUiScale(1.0f);
    panel.onResize(860, 840);
    for (int i = 0; i < 3; ++i) panel.renderFrame(ctrl, 1.0 / 60.0);
    {
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 30; ++i) panel.renderFrame(ctrl, 1.0 / 60.0);
        auto t1 = std::chrono::steady_clock::now();
        double avg1x = std::chrono::duration<double, std::milli>(t1 - t0).count() / 30.0;
        std::cout << "[PERF] settings_ui_1x avg_ms=" << std::fixed << std::setprecision(3) << avg1x << "\n";
        EXPECT(avg1x < 5.0);
    }
    EXPECT(panel.canvas().hasAnyOpaquePixel());
    EXPECT(panel.canvas().savePng("test_settings_ui.png"));

    panel.setUiScale(1.5f);
    EXPECT(panel.effectiveFontSize() > 24.0f);
    panel.onResize(1290, 1260);
    for (int i = 0; i < 3; ++i) panel.renderFrame(ctrl, 1.0 / 60.0);
    {
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 30; ++i) panel.renderFrame(ctrl, 1.0 / 60.0);
        auto t1 = std::chrono::steady_clock::now();
        double avg15x = std::chrono::duration<double, std::milli>(t1 - t0).count() / 30.0;
        std::cout << "[PERF] settings_ui_1_5x avg_ms=" << std::fixed << std::setprecision(3) << avg15x << "\n";
        EXPECT(avg15x < 10.0);
    }
    EXPECT(panel.canvas().hasAnyOpaquePixel());
    EXPECT(panel.canvas().savePng("test_settings_ui_hidpi.png"));
    panel.shutdown();

    std::cout << "[PASS] testDpiResponsiveSettingsAndCursor\n";
}

void testSystemCursorHideSync() {
    ControllerOptions cOpts{};
    cOpts.themeOverride = "anya";
    cOpts.registerThemesFn = registerAllThemes;
    AppController ctrl;
    EXPECT(ctrl.init(cOpts));
    ctrl.setGpuBackendActive(true, "D3D12");
    ctrl.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {600.0f, 500.0f});

    auto tickVis = [&](double t, bool visible, bool dragging = false) -> FrameOutput {
        InputSnapshot snap{};
        snap.cursorPos = {600.0f, 500.0f};
        snap.monitorRect = RectI{0, 0, 1920, 1080};
        snap.dpiScale = 1.0f;
        snap.time = t;
        snap.dragging = dragging;
        snap.systemCursorVisible = visible;
        return ctrl.stepAndRender(snap, 1.0 / 60.0);
    };

    double t = 0.0;
    FrameOutput fo = tickVis(t += 1.0 / 60.0, true, true);
    EXPECT(fo.charReq.visible && fo.charReq.alpha == 255);

    // 1-frame transient false blip must NOT falsely hide the character
    fo = tickVis(t += 1.0 / 60.0, false, true);
    EXPECT(fo.charReq.visible && fo.charReq.alpha == 255);

    // Sustained hidden cursor smoothly fades both character & prop to hidden
    for (int i = 0; i < 20; ++i) fo = tickVis(t += 1.0 / 60.0, false, true);
    EXPECT(!fo.charReq.visible && !fo.propReq.visible);

    // Restoring system cursor immediately brings character back and reaches full opacity
    fo = tickVis(t += 1.0 / 60.0, true, false);
    EXPECT(fo.charReq.visible);
    for (int i = 0; i < 12; ++i) fo = tickVis(t += 1.0 / 60.0, true, false);
    EXPECT(fo.charReq.visible && fo.charReq.alpha == 255);
    std::cout << "[PASS] testSystemCursorHideSync\n";
}

void testLoadingNoFalseWake() {
    ControllerOptions cOpts{};
    cOpts.themeOverride = "cat";
    cOpts.registerThemesFn = registerAllThemes;
    AppController ctrl;
    EXPECT(ctrl.init(cOpts));
    ctrl.setGpuBackendActive(true, "D3D12");
    ctrl.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {600.0f, 500.0f});

    auto stepQuiet = [&](double tSec, double quietSec, CursorSemantic sem) {
        InputSnapshot snap{};
        snap.cursorPos = {600.0f, 500.0f};
        snap.monitorRect = RectI{0, 0, 1920, 1080};
        snap.dpiScale = 1.0f;
        snap.time = tSec;
        snap.quietSeconds = quietSec;
        snap.semanticCursor = sem;
        ctrl.stepAndRender(snap, 1.0 / 60.0);
    };

    // 1. Let cat peacefully fall asleep (~5.5s stationary).
    double t = 0.0;
    for (int i = 0; i < 330; ++i) {
        t += 1.0 / 60.0;
        stepQuiet(t, t, CursorSemantic::Arrow);
    }
    PixelStats sleepStats = ctrl.charCanvas().computeStats();

    // 2. Feed transient Wait (0.2s) and AppStarting (0.5s) blips, then sustained Wait (1.2s).
    for (int i = 0; i < 12; ++i) { t += 1.0 / 60.0; stepQuiet(t, t, CursorSemantic::Wait); }
    for (int i = 0; i < 30; ++i) { t += 1.0 / 60.0; stepQuiet(t, t, CursorSemantic::AppStarting); }
    for (int i = 0; i < 72; ++i) {
        t += 1.0 / 60.0;
        stepQuiet(t, t, CursorSemantic::Wait);
        PixelStats st = ctrl.charCanvas().computeStats();
        // Cat MUST stay peacefully asleep (never hop upright / bounce minY upward!).
        EXPECT(std::abs(st.minY - sleepStats.minY) <= 10);
    }

    // 3. Sitting cat transitions smoothly to Loading on sustained Wait without jumping!
    ctrl.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {600.0f, 500.0f});
    t = 0.0;
    for (int i = 0; i < 90; ++i) { // ~1.5s quiet -> Sit
        t += 1.0 / 60.0;
        stepQuiet(t, t, CursorSemantic::Arrow);
    }
    PixelStats sitStats = ctrl.charCanvas().computeStats();
    uint64_t sitHash = ctrl.charCanvas().pixelHash();
    for (int i = 0; i < 72; ++i) { // 1.2s sustained Wait -> calm Loading spinner
        t += 1.0 / 60.0;
        stepQuiet(t, t, CursorSemantic::Wait);
        PixelStats st = ctrl.charCanvas().computeStats();
        EXPECT(std::abs(st.minY - sitStats.minY) <= 12);
    }
    EXPECT(ctrl.charCanvas().pixelHash() != sitHash);
    std::cout << "[PASS] testLoadingNoFalseWake\n";
}

void testCursorSprites() {
    constexpr size_t kN = static_cast<size_t>(SystemCursorSlot::Count);
    for (PointerMode mode : {PointerMode::AccentDot, PointerMode::MiniArrow}) {
        std::array<uint64_t, kN> hashes{};
        for (size_t i = 0; i < kN; ++i) {
            CursorSprite spr = renderSemanticCursorSprite(
                static_cast<SystemCursorSlot>(i), mode, 32, ColorF::fromHex(0xFF8FAB));
            EXPECT(spr.pbgra.size() == 32u * 32u * 4u);
            EXPECT(spr.hotX >= 0 && spr.hotX < 32);
            EXPECT(spr.hotY >= 0 && spr.hotY < 32);
            bool hasOpaque = false;
            for (size_t p = 3; p < spr.pbgra.size(); p += 4) {
                if (spr.pbgra[p] > 128) { hasOpaque = true; break; }
            }
            EXPECT(hasOpaque);
            hashes[i] = hashBytes(spr.pbgra);
        }
        EXPECT(hashes[static_cast<size_t>(SystemCursorSlot::IBeam)] != hashes[static_cast<size_t>(SystemCursorSlot::Normal)]);
        EXPECT(hashes[static_cast<size_t>(SystemCursorSlot::Hand)] != hashes[static_cast<size_t>(SystemCursorSlot::Normal)]);
        EXPECT(hashes[static_cast<size_t>(SystemCursorSlot::SizeWE)] != hashes[static_cast<size_t>(SystemCursorSlot::SizeNS)]);
        EXPECT(hashes[static_cast<size_t>(SystemCursorSlot::Wait)] != hashes[static_cast<size_t>(SystemCursorSlot::No)]);
    }
    std::cout << "[PASS] testCursorSprites\n";
}

void testHotReloadWatcher() {
    std::error_code ec;
    auto base = std::filesystem::temp_directory_path() / "animated_cursor_hotreload_test";
    std::filesystem::remove_all(base, ec);
    auto themesDir = base / "themes" / "demo";
    std::filesystem::create_directories(themesDir, ec);
    auto cfgPath = base / "config.ini";
    auto iniPath = themesDir / "theme.ini";
    { std::ofstream(cfgPath) << "[app]\ntheme_id = anya\n"; }
    { std::ofstream(iniPath) << "[theme]\nid = demo\n"; }

    HotReloadWatcher watcher;
    watcher.configure(cfgPath, {base / "themes"});
    watcher.markSelfConfigWrite();
    HotReloadEvents e0 = watcher.poll(1.0);
    EXPECT(!e0.configChanged && !e0.themesChanged);

    // External config edit triggers debounced configChanged
    { std::ofstream(cfgPath) << "[app]\ntheme_id = cat\nvariant_index = 1\n"; }
    (void)watcher.poll(2.0);
    HotReloadEvents eCfg = watcher.poll(3.0);
    EXPECT(eCfg.configChanged);

    // Theme directory change triggers debounced themesChanged
    { std::ofstream(themesDir / "extra.ini") << "[extra]\nval = 123\n"; }
    (void)watcher.poll(4.0);
    HotReloadEvents eTh = watcher.poll(5.0);
    EXPECT(eTh.themesChanged);

    auto ss = platform::queryStartupStatus();
    EXPECT(ss.supported);

    std::filesystem::remove_all(base, ec);
    std::cout << "[PASS] testHotReloadWatcher\n";
}

void testConfigStore() {
    auto tmp = std::filesystem::temp_directory_path() / "animated_cursor_test_cfg.ini";
    AppConfig a;
    EXPECT(std::abs(a.offsetX) < 0.01f && std::abs(a.offsetY) < 0.01f);
    a.themeId = "toothless";
    a.variantIndex = 1;
    a.sizeScale = 1.25f;
    a.chaseSpeed = 1.65f;
    a.pointerScale = 1.45f;
    a.offsetX = 110.0f;
    a.offsetY = 105.0f;
    a.pointerMode = PointerMode::MiniArrow;
    a.followMode = FollowMode::Direct;
    a.gpuRendering = false;
    a.targetFps = 120;
    a.stripCornerBadge = false;
    EXPECT(a.save(tmp));

    AppConfig b;
    EXPECT(b.load(tmp));
    EXPECT(b.themeId == "toothless");
    EXPECT(b.variantIndex == 1);
    EXPECT(std::abs(b.sizeScale - 1.25f) < 0.01f);
    EXPECT(std::abs(b.chaseSpeed - 1.65f) < 0.01f);
    EXPECT(std::abs(b.pointerScale - 1.45f) < 0.01f);
    EXPECT(std::abs(b.offsetX - 110.0f) < 0.1f);
    EXPECT(std::abs(b.offsetY - 105.0f) < 0.1f);
    EXPECT(b.pointerMode == PointerMode::MiniArrow);
    EXPECT(b.followMode == FollowMode::Direct);
    EXPECT(b.gpuRendering == false);
    EXPECT(b.targetFps == 120);
    EXPECT(b.stripCornerBadge == false);

    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    std::cout << "[PASS] testConfigStore\n";
}

void testAniLoader() {
    std::string envRoot = platform::getEnvUtf8("ANIMATED_CURSOR_ANYA_DIR");
    std::filesystem::path root = !envRoot.empty()
        ? pathFromUtf8(envRoot)
        : (platform::platformKey() == "windows"
            ? pathFromUtf8("K:/MouseCursor/ania/阿尼亚+拓展")
            : pathFromUtf8("/mnt/k/MouseCursor/ania/阿尼亚+拓展"));

    std::error_code ec;
    if (!std::filesystem::exists(root, ec)) {
        std::cout << "[SKIP] Anya asset directory not present: " << pathToUtf8(root) << "\n";
        return;
    }

    auto loadCheck = [&](const char* rel, size_t expectedFrames, const char* stripSpec, SpriteClip& clip) {
        std::filesystem::path p = root / pathFromUtf8(rel);
        bool ok = AniLoader::loadAni(p, parseStripSpec(stripSpec), clip, platform::decodePngBytes);
        EXPECT(ok);
        EXPECT(clip.frames.size() == expectedFrames);
        return ok;
    };

    SpriteClip arrow, link, cross, busy, working, beam, noClip, catEar, uniform;
    if (loadCheck("阿尼亚 基础/arrow.ani", 13, "disconnected_top_left", arrow)) {
        EXPECT(pixelAlpha(arrow.frames[0], 8, 8) == 0);
        EXPECT(pixelAlpha(arrow.frames[0], 75, 70) > 200);
    }
    if (loadCheck("阿尼亚 基础/link.ani", 13, "disconnected_top_left", link)) {
        EXPECT(pixelAlpha(link.frames[0], 8, 8) == 0);
        EXPECT(pixelAlpha(link.frames[0], 75, 70) > 200);
    }
    if (loadCheck("阿尼亚 基础/cross.ani", 17, "clear_rect:0,0,44,28;0,28,28,16", cross)) {
        EXPECT(pixelAlpha(cross.frames[0], 16, 16) == 0);
        EXPECT(pixelAlpha(cross.frames[0], 40, 20) == 0);
        EXPECT(pixelAlpha(cross.frames[0], 20, 40) == 0);
        EXPECT(pixelAlpha(cross.frames[0], 75, 70) > 200);
    }
    loadCheck("阿尼亚 基础/busy.ani", 13, "none", busy);
    loadCheck("阿尼亚 基础/working.ani", 17, "none", working);
    loadCheck("阿尼亚 基础/beam.ani", 17, "none", beam);
    loadCheck("阿尼亚 基础/no.ani", 17, "none", noClip);
    loadCheck("兽耳替换arrow.ani", 11, "disconnected_top_left", catEar);
    loadCheck("校服替换arrow.ani", 11, "disconnected_top_left", uniform);

    std::cout << "[PASS] testAniLoader (Anya 9 clips verified)\n";
}

void printCanvasReport(const char* label, const Canvas2D& c) {
    PixelStats st = c.computeStats();
    std::cout << "[HASH] " << label
              << " size=" << c.width() << "x" << c.height()
              << " opaque=" << st.opaqueCount
              << " fnv1a=0x" << std::hex << std::setw(16) << std::setfill('0') << c.pixelHash()
              << std::dec << std::setfill(' ') << "\n";
}

void generateContactSheets() {
    ThemeRuntimeOptions opts{};
    opts.scale = 1.0f;
    opts.offset = {0.0f, 0.0f};
    opts.stripCornerBadge = true;
    opts.pngDecoder = platform::decodePngBytes;

    const ColorF sheetBg = ColorF::fromHex(0xECEEF2);

    // 1. sheet_cat.png (mirrors scratch/catcursor_preview.png layout!)
    {
        CatTheme cat;
        cat.initialize(opts);
        Canvas2D sheet(720, 540);
        fillBackdrop(sheet, sheetBg);
        struct Case { bool orange; CatClipId clip; float t; float yaw; bool yarn; };
        const Case cases[12] = {
            {false, CatClipId::Idle,     0.00f, -0.7f, false},
            {false, CatClipId::Walk,     0.25f,  1.1f, false},
            {false, CatClipId::Run,      0.30f,  1.2f, false},
            {false, CatClipId::Sit,      0.20f, -0.7f, false},
            {false, CatClipId::Sleep,    0.50f, -0.7f, false},
            {false, CatClipId::PawLeft,  0.38f, -0.6f, false},
            {false, CatClipId::Meow,     0.40f, -0.5f, false},
            {false, CatClipId::SpinFall, 0.65f, -0.7f, false},
            {true,  CatClipId::Idle,     0.00f, -0.7f, false},
            {true,  CatClipId::Walk,     0.30f,  1.1f, false},
            {true,  CatClipId::Sit,      0.20f, -0.7f, false},
            {false, CatClipId::Idle,     0.00f,  0.0f, true}
        };
        for (int i = 0; i < 12; ++i) {
            int r = i / 4, c = i % 4;
            Vec2 pt{c * 180.0f + 90.0f, r * 180.0f + 122.0f};
            if (cases[i].yarn) {
                cat.renderYarnSample(sheet, {pt.x - 16.0f, pt.y - 4.0f}, 1.35f, 1.0f);
            } else {
                CatPose pose = cat_clips::sample(cases[i].clip, cases[i].t, cases[i].yaw);
                pose.root.yaw += cases[i].yaw;
                cat.renderPoseOnCanvas(sheet, pose, pt, 1.30f, cases[i].orange, 1.0f);
            }
        }
        EXPECT(sheet.savePng("sheet_cat.png"));
        printCanvasReport("sheet_cat", sheet);
    }

    // 2. sheet_toothless.png
    {
        ToothlessTheme dragon;
        dragon.initialize(opts);
        Canvas2D sheet(720, 540);
        fillBackdrop(sheet, sheetBg);
        struct Case { bool light; ToothlessTheme::DragonState st; float t; float yaw; bool orb; };
        const Case cases[12] = {
            {false, ToothlessTheme::DragonState::Idle,         0.2f, -0.7f, false},
            {false, ToothlessTheme::DragonState::Walk,         0.5f,  1.1f, false},
            {false, ToothlessTheme::DragonState::FlySprint,    0.3f,  1.0f, false},
            {false, ToothlessTheme::DragonState::Sit,          0.2f, -0.7f, false},
            {false, ToothlessTheme::DragonState::Sleep,        0.5f, -0.7f, false},
            {false, ToothlessTheme::DragonState::PouncePlasma, 0.3f, -0.6f, false},
            {false, ToothlessTheme::DragonState::Dance,        0.4f,  0.0f, false},
            {false, ToothlessTheme::DragonState::SpinFall,     1.4f, -0.7f, false},
            {true,  ToothlessTheme::DragonState::Idle,         0.2f, -0.7f, false},
            {true,  ToothlessTheme::DragonState::FlySprint,    0.3f,  1.0f, false},
            {true,  ToothlessTheme::DragonState::Dance,        0.4f,  0.0f, false},
            {false, ToothlessTheme::DragonState::Idle,         0.6f,  0.0f, true}
        };
        for (int i = 0; i < 12; ++i) {
            int r = i / 4, c = i % 4;
            Vec2 pt{c * 180.0f + 90.0f, r * 180.0f + 122.0f};
            if (cases[i].orb) {
                dragon.renderPlasmaOrbSample(sheet, {pt.x, pt.y - 24.0f}, 1.45f, 0.6f, 1.0f);
            } else {
                dragon.renderStateSample(sheet, cases[i].st, cases[i].t, cases[i].yaw, pt, 1.06f, cases[i].light, 1.0f);
            }
        }
        EXPECT(sheet.savePng("sheet_toothless.png"));
        printCanvasReport("sheet_toothless", sheet);
    }

    ThemeRuntimeOptions stickerOpts = opts;
    stickerOpts.variantIndex = kLegacyDeepSeekStickerVariant;

    // 3. sheet_pounce.png (Cat, Toothless, legacy DeepSeek sticker x [Run, Prep, Air, Land])
    {
        CatTheme cat; cat.initialize(opts);
        ToothlessTheme dragon; dragon.initialize(opts);
        AgentTheme ds(AgentKind::DeepSeek); ds.initialize(stickerOpts);

        Canvas2D sheet(720, 540);
        fillBackdrop(sheet, sheetBg);
        const ChaseState states[4] = {ChaseState::AccelerateRun, ChaseState::PouncePrep, ChaseState::PounceAir, ChaseState::PounceLand};

        for (int c = 0; c < 4; ++c) {
            float x = c * 180.0f + 90.0f;

            // Row 0: Cat facing right
            {
                CatPose pose;
                if (c == 0) pose = cat_clips::sample(CatClipId::Run, 0.30f, 1.25f);
                else if (c == 1) pose = cat_clips::sample(CatClipId::PouncePrep, 0.85f, 1.25f);
                else if (c == 2) {
                    pose = cat_clips::sample(CatClipId::PounceAir, 0.48f, 1.25f);
                    pose.root.y += 40.0f;
                    pose.shadow.scale *= 0.68f;
                    pose.shadow.alpha *= 0.56f;
                } else {
                    pose = cat_clips::sample(CatClipId::PounceLand, 0.25f, 1.25f);
                }
                pose.root.yaw += 1.25f;
                cat.renderPoseOnCanvas(sheet, pose, {x, 146.0f}, 1.08f, false, 1.0f);
            }

            // Row 1: Toothless winged swoop-pounce
            {
                ToothlessTheme::DragonState dst =
                    (c == 0) ? ToothlessTheme::DragonState::FlySprint :
                    (c == 1) ? ToothlessTheme::DragonState::PouncePrep :
                    (c == 2) ? ToothlessTheme::DragonState::PounceAir :
                               ToothlessTheme::DragonState::PounceLand;
                float prog = (c == 1) ? 0.85f : (c == 2) ? 0.45f : 0.28f;
                float airH = (c == 2) ? 46.0f : -1.0f;
                dragon.renderStateSample(sheet, dst, 0.35f, 1.20f, {x + (c == 0 ? 10.0f : 0.0f), 326.0f}, 0.84f, false, 1.0f, prog, airH);
            }

            // Row 2: DeepSeek side-profile run & leap
            {
                float airH = (c == 2) ? 32.0f : 0.0f;
                float stride = (c == 0) ? 1.45f : 0.45f * kTau;
                static_cast<HumanoidTheme&>(ds).renderStateSample(
                    sheet, HumanoidExpr::Normal, stickerOpts.variantIndex, {x, 514.0f}, 1.00f, 0.45f, 1.0f,
                    states[c], stride, airH, 1.0f);
            }
        }
        EXPECT(sheet.savePng("sheet_pounce.png"));
        printCanvasReport("sheet_pounce", sheet);
    }

    // 4. sheet_cursors.png (All 14 semantic cursors on split light #F5F6FA / dark #2E303D cells!)
    {
        Canvas2D sheet(700, 360);
        fillBackdrop(sheet, ColorF::fromHex(0x2E303D));
        const ColorF accent = ColorF::fromHex(0xFF8FAB);
        for (int m = 0; m < 2; ++m) {
            PointerMode mode = (m == 0) ? PointerMode::AccentDot : PointerMode::MiniArrow;
            for (int i = 0; i < static_cast<int>(SystemCursorSlot::Count); ++i) {
                int r = m * 2 + (i / 7);
                int c = i % 7;
                float cx = c * 100.0f + 50.0f;
                float cy = r * 90.0f + 45.0f;
                Path2D cell;
                cell.addRoundedRect({cx - 42.0f, cy - 38.0f, cx + 42.0f, cy + 38.0f}, 8.0f);
                sheet.fillPath(cell, ColorF::fromHex(0x393C4C));
                sheet.pushClip(cell);
                Path2D leftHalf;
                leftHalf.addRoundedRect({cx - 42.0f, cy - 38.0f, cx, cy + 38.0f}, 0.0f);
                sheet.fillPath(leftHalf, ColorF::fromHex(0xF5F6FA));
                sheet.popClip();
                CursorSprite spr = renderSemanticCursorSprite(static_cast<SystemCursorSlot>(i), mode, 64, accent);
                SpriteFrame sf{};
                sf.width = spr.size;
                sf.height = spr.size;
                sf.pbgra = std::move(spr.pbgra);
                sheet.drawSprite(sf, {cx - 30.0f, cy - 30.0f, cx + 30.0f, cy + 30.0f}, 1.0f, false);
            }
        }
        EXPECT(sheet.savePng("sheet_cursors.png"));
        printCanvasReport("sheet_cursors", sheet);
    }

    // 5. sheet_deepseek_variants.png (legacy DeepSeek sticker x [Idle, Action, Run, Pounce, Sleep])
    {
        const int cw = 192, ch = 208;
        Canvas2D sheet(cw * 5, ch);
        fillBackdrop(sheet, sheetBg);
        struct PoseEntry { HumanoidExpr expr; ChaseState loco; float airH; };
        const PoseEntry poses[5] = {
            {HumanoidExpr::Normal,  ChaseState::Idle,          0.0f},
            {HumanoidExpr::Excited, ChaseState::Idle,          0.0f},
            {HumanoidExpr::Normal,  ChaseState::AccelerateRun, 0.0f},
            {HumanoidExpr::Normal,  ChaseState::PounceAir,    16.0f},
            {HumanoidExpr::Sleep,   ChaseState::Idle,          0.0f}
        };
        ThemeRuntimeOptions vo = stickerOpts;
        vo.bodyType = BodyType::Chibi;
        AgentTheme ds(AgentKind::DeepSeek);
        EXPECT(ds.initialize(vo));
        ds.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
        for (int p = 0; p < 5; ++p) {
            Canvas2D cell(cw, ch);
            static_cast<HumanoidTheme&>(ds).renderStateSample(
                cell, poses[p].expr, vo.variantIndex, {cw * 0.5f, ch * 0.87f}, 1.0f, 0.45f, 1.0f,
                poses[p].loco, 0.8f, poses[p].airH, 1.0f);
            sheet.drawPbgra(cell.data(), cw, ch,
                            RectF{static_cast<float>(p * cw), 0.0f,
                                  static_cast<float>((p + 1) * cw), static_cast<float>(ch)});
        }
        EXPECT(sheet.savePng("sheet_deepseek_variants.png"));
        printCanvasReport("sheet_deepseek_variants", sheet);
    }

    auto drawCloseupCard = [&](Canvas2D& dst, int col, int row, int cw, int ch, char tag, ColorF acc) {
        float x0 = col * static_cast<float>(cw);
        float y0 = row * static_cast<float>(ch);
        Path2D card;
        card.addRoundedRect({x0 + 8.0f, y0 + 8.0f, x0 + cw - 8.0f, y0 + ch - 8.0f}, 14.0f);
        dst.fillPath(card, ColorF::fromHex(0xE1E5EC));
        drawCandidateBadgeLocal(dst, {x0 + 22.0f, y0 + 22.0f}, tag, acc);
    };

    // 6. sheet_zoomed_closeup.png (Cat, Night Fury, Light Fury, legacy DeepSeek sticker)
    {
        const int cw = 400, ch = 420;
        Canvas2D sheet(cw * 2, ch * 2);
        fillBackdrop(sheet, sheetBg);

        // Cell (0,0): Cat 2.5x
        {
            drawCloseupCard(sheet, 0, 0, cw, ch, '1', ColorF::fromHex(0xFF9F43));
            CatTheme cat;
            cat.initialize(opts);
            CatPose pose = cat_clips::sample(CatClipId::Idle, 0.0f, -0.35f);
            pose.root.yaw -= 0.35f;
            cat.renderPoseOnCanvas(sheet, pose, {cw * 0.5f, ch * 0.72f}, 2.5f, false, 1.0f);
        }
        // Cell (1,0): Night Fury Toothless 2.3x
        {
            drawCloseupCard(sheet, 1, 0, cw, ch, '2', ColorF::fromHex(0x36B54C));
            ToothlessTheme dragon;
            dragon.initialize(opts);
            dragon.renderStateSample(sheet, ToothlessTheme::DragonState::Idle, 0.2f, -0.35f,
                                     {cw * 1.5f, ch * 0.74f}, 2.3f, false, 1.0f);
        }
        // Cell (0,1): Light Fury Toothless 2.3x
        {
            drawCloseupCard(sheet, 0, 1, cw, ch, '3', ColorF::fromHex(0x4CC9FF));
            ToothlessTheme dragon;
            dragon.initialize(opts);
            dragon.renderStateSample(sheet, ToothlessTheme::DragonState::Idle, 0.2f, -0.35f,
                                     {cw * 0.5f, ch * 1.74f}, 2.3f, true, 1.0f);
        }
        // Cell (1,1): legacy DeepSeek sticker 2.5x
        {
            drawCloseupCard(sheet, 1, 1, cw, ch, '4', ColorF::fromHex(0x4968A8));
            ThemeRuntimeOptions vo = stickerOpts;
            vo.scale = 2.5f;
            vo.bodyType = BodyType::Chibi;
            AgentTheme ds(AgentKind::DeepSeek);
            EXPECT(ds.initialize(vo));
            ds.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {960.0f, 540.0f});
            static_cast<HumanoidTheme&>(ds).renderStateSample(
                sheet, HumanoidExpr::Normal, vo.variantIndex,
                {cw * 1.5f, ch * 1.88f},
                2.5f, 0.45f, 1.0f, ChaseState::Idle, 0.0f, 0.0f, 1.0f);
        }
        EXPECT(sheet.savePng("sheet_zoomed_closeup.png"));
        printCanvasReport("sheet_zoomed_closeup", sheet);
    }

    // 7. sheet_toothless_closeup.png (3x2 grid at 2.3x close-up of Night Fury & Light Fury expressions)
    {
        const int cw = 380, ch = 400;
        Canvas2D sheet(cw * 3, ch * 2);
        fillBackdrop(sheet, sheetBg);
        ToothlessTheme dragon;
        dragon.initialize(opts);
        struct DragonCloseCase {
            int col, row;
            ColorF badge;
            ToothlessTheme::DragonState st;
            float t, yaw;
            bool light;
            float originYFrac;
        };
        const DragonCloseCase cases[6] = {
            {0, 0, ColorF::fromHex(0x36B54C), ToothlessTheme::DragonState::Idle,         0.2f, -0.35f, false, 0.74f},
            {1, 0, ColorF::fromHex(0x36B54C), ToothlessTheme::DragonState::Dance,        0.35f, 0.0f,  false, 0.80f},
            {2, 0, ColorF::fromHex(0x8E52FF), ToothlessTheme::DragonState::PouncePlasma, 0.30f, -0.35f, false, 0.74f},
            {0, 1, ColorF::fromHex(0x526082), ToothlessTheme::DragonState::Sleep,        0.50f, -0.55f, false, 0.68f},
            {1, 1, ColorF::fromHex(0x4CC9FF), ToothlessTheme::DragonState::Idle,         0.2f, -0.35f, true,  0.74f},
            {2, 1, ColorF::fromHex(0x4CC9FF), ToothlessTheme::DragonState::Dance,        0.35f, 0.0f,  true,  0.80f}
        };
        for (int i = 0; i < 6; ++i) {
            const auto& cs = cases[i];
            drawCloseupCard(sheet, cs.col, cs.row, cw, ch, static_cast<char>('1' + i), cs.badge);
            float x0 = cs.col * static_cast<float>(cw);
            float y0 = cs.row * static_cast<float>(ch);
            dragon.renderStateSample(sheet, cs.st, cs.t, cs.yaw,
                                     {x0 + cw * 0.5f, y0 + ch * cs.originYFrac}, 2.3f, cs.light, 1.0f);
        }
        EXPECT(sheet.savePng("sheet_toothless_closeup.png"));
        printCanvasReport("sheet_toothless_closeup", sheet);
    }
}

void testThemesAndRender() {
    ThemeRegistry reg;
    registerAllThemes(reg);
    EXPECT(reg.entries().size() == 4);
    EXPECT(reg.findById("cat") != nullptr);
    EXPECT(reg.findById("dog") != nullptr);
    EXPECT(reg.findById("toothless") != nullptr);
    EXPECT(reg.findById("deepseek") != nullptr);
    EXPECT(reg.findById("anya") == nullptr);
    EXPECT(reg.findById("slime") == nullptr);
    EXPECT(reg.findById("gemini") == nullptr);
    EXPECT(reg.findById("claude") == nullptr);
    EXPECT(reg.findById("codex") == nullptr);

    if (const auto* e = reg.findById("dog")) EXPECT(e->meta.variants.size() == 5);
    if (const auto* e = reg.findById("toothless")) EXPECT(e->meta.variants.size() == 2);
    if (const auto* e = reg.findById("cat")) EXPECT(e->meta.variants.size() == 2);
    if (const auto* e = reg.findById("deepseek")) {
        const auto& variants = e->meta.variants;
        EXPECT(variants.size() == 3);
        EXPECT(!variants.empty() && variants[0].isModel3D && !variants[0].isStatic);
        EXPECT(variants.size() > kStaticDeepSeekVariant && variants[kStaticDeepSeekVariant].isStatic);
    }

    // Test both default cursor-chase (0,0) AND custom lower-right offset (92,98).
    for (Vec2 off : {Vec2{0.0f, 0.0f}, Vec2{92.0f, 98.0f}}) {
        auto cat = reg.createTheme("cat");
        ThemeRuntimeOptions ro{};
        ro.offset = off;
        ro.scale = 1.0f;
        EXPECT(cat->initialize(ro));
        cat->onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
        for (int i = 0; i < 40; ++i) {
            InputSnapshot snap{};
            snap.cursorPos = {500.0f, 500.0f};
            snap.dpiScale = 1.0f;
            snap.time = (i + 1) / 60.0;
            cat->update(snap, 1.0 / 60.0);
        }
        auto req = cat->characterLayerRequest();
        float cx = req.screenX + req.width * 0.5f;
        float cy = req.screenY + req.height * 0.75f;
        if (off.x == 0.0f && off.y == 0.0f) {
            // Rests cleanly at bottom-right of cursor!
            EXPECT(cx > 525.0f && cy > 525.0f);
            EXPECT(std::hypot(cx - 500.0f, cy - 500.0f) < 120.0f);
        } else {
            EXPECT(cx > 540.0f && cy > 530.0f);
        }
    }

    generateContactSheets();

    // Offscreen Dear ImGui Settings Panel render test
    ControllerOptions cOpts{};
    cOpts.pngDecoder = platform::decodePngBytes;
    cOpts.registerThemesFn = registerAllThemes;
    AppController ctrl;
    EXPECT(ctrl.init(cOpts));
    ctrl.setGpuBackendActive(true, "D3D12");
    ui::SettingsPanel panel;
    EXPECT(panel.init(840, 760));
    for (int i = 0; i < 6; ++i) panel.renderFrame(ctrl, 1.0 / 60.0);
    EXPECT(panel.canvas().hasAnyOpaquePixel());
    EXPECT(panel.canvas().savePng("test_settings_ui.png"));
    printCanvasReport("settings_ui", panel.canvas());
    std::cout << "[INFO] settings_ui cjk_font=" << (panel.hasCjkFont() ? "yes" : "fallback") << "\n";
    panel.shutdown();

    auto iconPx = Canvas2D::renderIconPixels(128, ColorF::fromHex(0xFF455E));
    EXPECT(Canvas2D::writePngFromPbgra("test_icon_128.png", 128, 128, iconPx.data()));
    std::cout << "[PASS] testThemesAndRender\n";
}

void testAgentRenderPerformance() {
    ThemeRuntimeOptions opts{};
    opts.scale = 1.0f;
    opts.offset = {0.0f, 0.0f};
    opts.pngDecoder = platform::decodePngBytes;

    {
        opts.variantIndex = kLegacyDeepSeekStickerVariant;
        AgentTheme ag(AgentKind::DeepSeek);
        EXPECT(ag.initialize(opts));
        ag.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {600.0f, 500.0f});
        LayerRequest req = ag.characterLayerRequest();
        Canvas2D canvas(req.width, req.height);
        auto t0 = std::chrono::steady_clock::now();
        constexpr int kFrames = 120;
        for (int f = 0; f < kFrames; ++f) {
            InputSnapshot snap{};
            snap.cursorPos = {600.0f + std::sin(f * 0.1f) * 140.0f, 500.0f + std::cos(f * 0.08f) * 60.0f};
            snap.monitorRect = RectI{0, 0, 1920, 1080};
            snap.dpiScale = 1.0f;
            snap.time = (f + 1) / 60.0;
            ag.update(snap, 1.0 / 60.0);
            canvas.clear();
            ag.renderCharacter(canvas, 1.0f);
        }
        auto t1 = std::chrono::steady_clock::now();
        double avgMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / kFrames;
        std::cout << "[PERF] deepseek_legacy_sticker avg_frame_ms=" << std::fixed << std::setprecision(3) << avgMs << "\n";
        EXPECT(avgMs < 4.0);
    }
    std::cout << "[PASS] testAgentRenderPerformance\n";
}

} // namespace

void testChaseC1VelocityAndBoundedJerk() {
    RectI mon{0, 0, 2560, 1440};
    ChaseProfile prof = ChaseProfile::anya();
    auto checkScenario = [&](const char* label, Vec2 start, Vec2 end1, Vec2 end2, bool pounce, int switchAt) {
        (void)label;
        ChaseController cc(prof);
        cc.reset(start, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        Vec2 prevV{};
        float maxDvDt = 0.0f;
        const float dt = 1.0f / 120.0f;
        for (int i = 0; i < 260; ++i) {
            Vec2 tgt = (switchAt >= 0 && i >= switchAt) ? end2 : end1;
            Vec2 prevTgt = (switchAt >= 0 && i == switchAt) ? end1 : ((i == 0) ? start : tgt);
            ChaseInput in{};
            in.cursorPos = tgt;
            in.cursorDelta = tgt - prevTgt;
            in.cursorSpeed = length2(in.cursorDelta) / dt;
            in.quietSeconds = (i > 0 && length2(in.cursorDelta) < 0.1f) ? (i * dt) : 0.0;
            in.monitorRect = mon;
            in.allowPounce = pounce;
            ChaseOutput o = cc.step(in, dt);
            if (i > 0) {
                float dvDt = length2(o.velocity - prevV) / dt;
                maxDvDt = std::max(maxDvDt, dvDt);
            }
            prevV = o.velocity;
        }
        // Verify zero velocity snaps (speed continuity + bounded 2D accel incl. curved pounce arc / 180 reversal).
        const float limit = (switchAt >= 0 || pounce) ? 11500.0f : 7800.0f;
        EXPECT(maxDvDt <= limit);
    };
    checkScenario("900px_pounce", {300, 500}, {1200, 500}, {1200, 500}, true, -1);
    checkScenario("500px_nopounce", {300, 500}, {800, 500}, {800, 500}, false, -1);
    checkScenario("180_reversal", {300, 500}, {1200, 500}, {300, 500}, false, 60);
    std::cout << "[PASS] testChaseC1VelocityAndBoundedJerk\n";
}

void testChaseFrameRateInvarianceAndSpikeStability() {
    RectI mon{0, 0, 1920, 1080};
    auto runAtHz = [&](int hz) -> Vec2 {
        ChaseController cc(ChaseProfile::chibiAgent());
        cc.reset({200, 500}, mon, 1.0f, 1.0f, {0, 0});
        const float dt = 1.0f / static_cast<float>(hz);
        const int steps = static_cast<int>(std::round(0.55f * hz));
        ChaseOutput o{};
        for (int i = 0; i < steps; ++i) {
            float t = (i + 1) * dt;
            Vec2 cur{200.0f + 600.0f * smoothstep(0.0f, 0.4f, t), 500.0f + 120.0f * std::sin(t * 4.0f)};
            float pt = i * dt;
            Vec2 pcur{200.0f + 600.0f * smoothstep(0.0f, 0.4f, pt), 500.0f + 120.0f * std::sin(pt * 4.0f)};
            ChaseInput in{};
            in.cursorPos = cur;
            in.cursorDelta = cur - pcur;
            in.cursorSpeed = length2(in.cursorDelta) / dt;
            in.monitorRect = mon;
            in.allowPounce = false;
            o = cc.step(in, dt);
            EXPECT(std::isfinite(o.position.x) && std::isfinite(o.position.y));
        }
        return o.position;
    };
    Vec2 p30 = runAtHz(30);
    Vec2 p60 = runAtHz(60);
    Vec2 p120 = runAtHz(120);
    Vec2 p240 = runAtHz(240);
    EXPECT(length2(p30 - p240) < 28.0f);
    EXPECT(length2(p60 - p120) < 12.0f);

    // Extreme dt spike safety
    ChaseController cc(ChaseProfile::anya());
    cc.reset({400, 400}, mon, 1.0f, 1.0f, {0, 0});
    ChaseInput in{};
    in.cursorPos = {1100, 600};
    in.cursorDelta = {700, 200};
    in.monitorRect = mon;
    ChaseOutput sp1 = cc.step(in, 0.05f);
    ChaseOutput sp2 = cc.step(in, 0.25f);
    EXPECT(std::isfinite(sp1.position.x) && std::isfinite(sp2.position.x));
    std::cout << "[PASS] testChaseFrameRateInvarianceAndSpikeStability\n";
}

void testChaseZeroCrossingSmoothOrbit() {
    RectI mon{0, 0, 1920, 1080};
    ChaseProfile prof = ChaseProfile::anya();
    const Vec2 center{960.0f, 540.0f};
    for (int i = 0; i < 8; ++i) {
        float ang = static_cast<float>(i) * (kTau / 8.0f);
        Vec2 start{center.x + std::cos(ang) * 280.0f, center.y + std::sin(ang) * 220.0f};
        ChaseController cc(prof);
        cc.reset(start, mon, 1.0f, 1.0f, {0, 0});
        Vec2 prev = cc.lastOutput().position;
        float minNd = 99.0f;
        float maxStep = 0.0f;
        for (int k = 0; k < 180; ++k) {
            ChaseInput in{};
            in.cursorPos = center;
            in.cursorDelta = (k == 0) ? (center - start) : Vec2{};
            in.cursorSpeed = (k == 0) ? 1400.0f : 0.0f;
            in.quietSeconds = static_cast<double>(k) / 60.0;
            in.monitorRect = mon;
            in.allowPounce = false;
            ChaseOutput o = cc.step(in, 1.0f / 60.0f);
            float nd = std::hypot((o.position.x - center.x) / prof.focusAvoidRadiusX,
                                  (o.position.y + prof.bodyCenterOffsetY - center.y) / prof.focusAvoidRadiusY);
            minNd = std::min(minNd, nd);
            maxStep = std::max(maxStep, length2(o.position - prev));
            prev = o.position;
        }
        EXPECT(minNd >= 0.94f);
        EXPECT(maxStep <= prof.runSpeed * 1.35f / 60.0f + 4.0f);
    }
    std::cout << "[PASS] testChaseZeroCrossingSmoothOrbit\n";
}

void testChaseHysteresisNoFlicker() {
    RectI mon{0, 0, 1920, 1080};
    ChaseProfile prof = ChaseProfile::anya();
    // 1. Right/bottom border jitter must not flip rest anchor repeatedly.
    {
        ChaseController cc(prof);
        cc.reset({1780, 1000}, mon, 1.0f, 1.0f, {0, 0});
        int flips = 0;
        float prevSide = 0.0f;
        for (int i = 0; i < 120; ++i) {
            float jx = std::sin(i * 0.4f) * 4.0f;
            ChaseInput in{};
            in.cursorPos = {1798.0f + jx, 1000.0f};
            in.monitorRect = mon;
            in.quietSeconds = 1.0;
            ChaseOutput o = cc.step(in, 1.0f / 60.0f);
            float side = (o.desiredTarget.x >= in.cursorPos.x) ? 1.0f : -1.0f;
            if (i > 20 && side != prevSide) ++flips;
            prevSide = side;
        }
        EXPECT(flips == 0);
    }
    // 2. Vertical movement with tiny +-20 px/s horizontal wobble must not flip facingDirSmooth!
    {
        ChaseController cc(prof);
        cc.reset({800, 200}, mon, 1.0f, 1.0f, {0, 0});
        int flips = 0;
        float prevSign = 1.0f;
        for (int i = 0; i < 180; ++i) {
            float vx = std::sin(i * 0.5f) * 20.0f;
            ChaseInput in{};
            in.cursorPos = {800.0f + vx / 60.0f, 200.0f + i * 4.5f};
            in.cursorDelta = {vx / 60.0f, 4.5f};
            in.cursorSpeed = 270.0f;
            in.monitorRect = mon;
            ChaseOutput o = cc.step(in, 1.0f / 60.0f);
            float sg = (o.facingDirSmooth >= 0.0f) ? 1.0f : -1.0f;
            if (i > 45 && sg != prevSign) ++flips;
            prevSign = sg;
        }
        EXPECT(flips == 0);
    }
    std::cout << "[PASS] testChaseHysteresisNoFlicker\n";
}

void testChaseMixedDpiLShapedMonitors() {
    RectI mon1{0, 0, 1920, 1080};
    RectI mon2{1920, -360, 4480, 1080};
    ChaseController cc(ChaseProfile::anya());
    cc.reset({1750, 120}, mon1, 1.0f, 1.0f, {0, 0});
    cc.onMonitorSwitched(mon2, 1.5f);
    float prevSp = cc.lastOutput().speed;
    for (int i = 0; i < 120; ++i) {
        ChaseInput in{};
        in.cursorPos = {2300.0f, -180.0f};
        in.cursorDelta = (i == 0) ? Vec2{550.0f, -300.0f} : Vec2{};
        in.cursorSpeed = (i == 0) ? 1800.0f : 0.0f;
        in.monitorRect = mon2;
        in.dpiScale = 1.5f;
        ChaseOutput o = cc.step(in, 1.0f / 60.0f);
        bool inMon1 = (o.position.x >= mon1.left - 1 && o.position.x <= mon1.right + 1 &&
                       o.position.y >= mon1.top - 1 && o.position.y <= mon1.bottom + 1);
        bool inMon2 = (o.position.x >= mon2.left - 1 && o.position.x <= mon2.right + 1 &&
                       o.position.y >= mon2.top - 1 && o.position.y <= mon2.bottom + 1);
        EXPECT(inMon1 || inMon2);
        if (i == 0) EXPECT(std::abs(o.speed - prevSp) < 120.0f);
        prevSp = o.speed;
    }
    std::cout << "[PASS] testChaseMixedDpiLShapedMonitors\n";
}

void testEnglishTypingCursorVisibility() {
    CursorVisibilityFilter f;
    // 1. Windowed English typing vanish stays visible!
    EXPECT(f.evaluate({true, false, false, false}) == true);
    EXPECT(f.evaluate({false, false, false, true}) == true);
    EXPECT(f.isHiddenByTyping());
    EXPECT(f.evaluate({false, false, false, false}) == true);
    // 2. Entering fullscreen while typing-hidden immediately hides!
    EXPECT(f.evaluate({false, false, true, false}) == false);
    EXPECT(!f.isHiddenByTyping());
    // 3. Mouse move brings cursor back.
    EXPECT(f.evaluate({true, false, false, false}) == true);
    // 4. Windowed video idle-hide (no recent typing) hides!
    EXPECT(f.evaluate({false, false, false, false}) == false);
    // 5. Fullscreen WASD game (recent keyboard BUT fullscreen) hides!
    EXPECT(f.evaluate({true, false, false, false}) == true);
    EXPECT(f.evaluate({false, false, true, true}) == false);
    // 6. Touch suppression hides!
    EXPECT(f.evaluate({true, false, false, false}) == true);
    EXPECT(f.evaluate({false, true, false, true}) == false);
    std::cout << "[PASS] testEnglishTypingCursorVisibility\n";
}

void testHumanoidStrideAndSubpixelPerf() {
    ThemeRuntimeOptions opts{};
    opts.scale = 1.0f;
    opts.offset = {0.0f, 0.0f};
    opts.pngDecoder = platform::decodePngBytes;

    {
        opts.variantIndex = kLegacyDeepSeekStickerVariant;
        AgentTheme ds(AgentKind::DeepSeek);
        EXPECT(ds.initialize(opts));
        ds.onMonitorChanged(RectI{0, 0, 3840, 2160}, 1.75f, {1200.0f, 1000.0f});
        LayerRequest req = ds.characterLayerRequest();
        // Tight bounds check (<= 192x224 DIP @ 1.0x!)
        EXPECT(req.width <= 192 && req.height <= 224);
        EXPECT(req.subpixelX >= 0.0f && req.subpixelX < (1.0f / 1.75f) + 0.01f);
        EXPECT(req.subpixelY >= 0.0f && req.subpixelY < (1.0f / 1.75f) + 0.01f);

        int pxW = static_cast<int>(std::ceil(req.width * 1.75f));
        int pxH = static_cast<int>(std::ceil(req.height * 1.75f));
        Canvas2D canvas(pxW, pxH);
        auto t0 = std::chrono::steady_clock::now();
        constexpr int kFrames = 120;
        for (int f = 0; f < kFrames; ++f) {
            InputSnapshot snap{};
            snap.cursorPos = {1200.0f + std::sin(f * 0.08f) * 260.0f, 1000.0f + std::cos(f * 0.06f) * 90.0f};
            snap.monitorRect = RectI{0, 0, 3840, 2160};
            snap.dpiScale = 1.75f;
            snap.time = (f + 1) / 60.0;
            ds.update(snap, 1.0 / 60.0);
            canvas.clear();
            ds.renderCharacter(canvas, 1.75f);
        }
        auto t1 = std::chrono::steady_clock::now();
        double avgMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / kFrames;
        std::cout << "[PERF@175%] deepseek_legacy_sticker size=" << req.width << "x" << req.height
                  << "DIP (" << pxW << "x" << pxH << "px) runFrames=" << ds.runFrameCount(opts.variantIndex)
                  << " avg_ms=" << std::fixed << std::setprecision(3) << avgMs << "\n";
        EXPECT(avgMs < 3.5);
    }
    std::cout << "[PASS] testHumanoidStrideAndSubpixelPerf\n";
}

void testChaseSpeedCompletionTimeScaling() {
    RectI mon{0, 0, 1920, 1080};
    auto measure = [&](const ChaseProfile& prof, float speedScale, float& outMinNd, float& outMaxSp) -> float {
        ChaseController cc(prof);
        Vec2 start{300.0f, 300.0f};
        Vec2 target{1200.0f, 720.0f};
        cc.reset(start, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        outMinNd = 99.0f;
        outMaxSp = 0.0f;
        float finishTime = 6.0f;
        constexpr float dt = 1.0f / 120.0f;
        for (int i = 1; i <= 720; ++i) {
            float t = static_cast<float>(i) * dt;
            ChaseInput in{};
            in.cursorPos = target;
            in.cursorDelta = (i == 1) ? (target - start) : Vec2{};
            in.cursorSpeed = (i == 1) ? 2400.0f : 0.0f;
            in.quietSeconds = static_cast<double>(t);
            in.monitorRect = mon;
            in.scale = 1.0f;
            in.dpiScale = 1.0f;
            in.speedScale = speedScale;
            in.allowPounce = true;
            ChaseOutput o = cc.step(in, dt);
            EXPECT(std::isfinite(o.position.x) && std::isfinite(o.position.y));
            EXPECT(std::isfinite(o.speed));
            outMaxSp = std::max(outMaxSp, o.speed);
            float nd = std::hypot((o.position.x - target.x) / prof.focusAvoidRadiusX,
                                  (o.position.y + prof.bodyCenterOffsetY - target.y) / prof.focusAvoidRadiusY);
            outMinNd = std::min(outMinNd, nd);
            float dist = length2(o.desiredTarget - o.position);
            if (dist < 18.0f && o.speed < 45.0f && o.state == ChaseState::Idle) {
                finishTime = t;
                break;
            }
        }
        return finishTime;
    };

    const ChaseProfile profiles[2] = {ChaseProfile::anya(), ChaseProfile::cat()};
    const char* names[2] = {"anya", "cat"};
    for (int p = 0; p < 2; ++p) {
        float nd05 = 0.0f, nd10 = 0.0f, nd20 = 0.0f;
        float sp05 = 0.0f, sp10 = 0.0f, sp20 = 0.0f;
        float t05 = measure(profiles[p], 0.50f, nd05, sp05);
        float t10 = measure(profiles[p], 1.00f, nd10, sp10);
        float t20 = measure(profiles[p], 2.00f, nd20, sp20);
        std::cout << "[SPEED] " << names[p]
                  << " T(0.5x)=" << std::fixed << std::setprecision(3) << t05 << "s"
                  << " T(1.0x)=" << t10 << "s"
                  << " T(2.0x)=" << t20 << "s"
                  << " minNd=(" << nd05 << "," << nd10 << "," << nd20 << ")\n";
        EXPECT(t05 > t10 * 1.45f);
        EXPECT(t20 < t10 * 0.68f);
        EXPECT(nd05 >= 0.92f && nd10 >= 0.92f && nd20 >= 0.92f);
        EXPECT(sp05 < 3500.0f && sp10 < 5000.0f && sp20 < 8500.0f);
    }
    std::cout << "[PASS] testChaseSpeedCompletionTimeScaling\n";
}

void testHumanoidVolumetric3DTurn() {
    ThemeRuntimeOptions opts{};
    opts.variantIndex = kLegacyDeepSeekStickerVariant;
    opts.scale = 1.0f;
    opts.offset = {0.0f, 0.0f};
    opts.pngDecoder = platform::decodePngBytes;

    AgentTheme ds(AgentKind::DeepSeek);
    EXPECT(ds.initialize(opts));

    const float angles[7] = {-1.42f, -0.95f, -0.45f, 0.0f, 0.45f, 0.95f, 1.42f};
    {
        int widths[7]{};
        for (int c = 0; c < 7; ++c) {
            Canvas2D tmp(192, 224);
            ds.renderTurnSample(tmp, opts.variantIndex, angles[c], 0.0f,
                                ChaseState::AccelerateRun, 1.1f, {96.0f, 184.0f}, 1.0f, 1.0f);
            PixelStats st = tmp.computeStats(24);
            EXPECT(st.opaqueCount > 200);
            widths[c] = st.maxX - st.minX + 1;
        }
        int frontW = widths[3];
        EXPECT(frontW >= 32);
        for (int c = 0; c < 7; ++c) {
            EXPECT(widths[c] >= static_cast<int>(frontW * 0.62f));
        }
        std::cout << "[3D-TURN] deepseek_legacy_sticker widths=["
                  << widths[0] << "," << widths[1] << "," << widths[2] << ","
                  << widths[3] << "," << widths[4] << "," << widths[5] << ","
                  << widths[6] << "] front=" << frontW << "\n";
    }

    // Idle cursor-look 3D parallax check (left vs right changes rendered image, foot anchor steady!).
    {
        auto renderIdleLook = [&](float dxCursor, PixelStats& outStats) -> uint64_t {
            ds.setVariant(opts.variantIndex);
            ds.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {900.0f, 540.0f});
            for (int f = 0; f < 30; ++f) {
                InputSnapshot snap{};
                snap.cursorPos = {900.0f + dxCursor, 500.0f};
                snap.monitorRect = RectI{0, 0, 1920, 1080};
                snap.dpiScale = 1.0f;
                snap.time = (f + 1) / 60.0;
                snap.quietSeconds = 0.2;
                ds.update(snap, 1.0 / 60.0);
            }
            Canvas2D c(192, 224);
            ds.renderCharacter(c, 1.0f);
            outStats = c.computeStats(24);
            return c.pixelHash();
        };
        PixelStats stL{}, stR{};
        uint64_t hL = renderIdleLook(-220.0f, stL);
        uint64_t hR = renderIdleLook(220.0f, stR);
        EXPECT(hL != hR);
        EXPECT(std::abs(stL.maxY - stR.maxY) <= 3);
    }

    // Contact sheet: sheet_humanoid_3d_turn.png (legacy DeepSeek sticker x 7 turn angles)
    Canvas2D sheet(7 * 140, 156);
    fillBackdrop(sheet, ColorF::fromHex(0xECEEF2));
    for (int c = 0; c < 7; ++c) {
        Vec2 pivot{c * 140.0f + 70.0f, 132.0f};
        ds.renderTurnSample(sheet, opts.variantIndex, angles[c], 0.0f,
                            ChaseState::AccelerateRun, 1.1f, pivot, 1.10f, 1.0f);
    }
    EXPECT(sheet.savePng("sheet_humanoid_3d_turn.png"));
    printCanvasReport("sheet_humanoid_3d_turn", sheet);
    std::cout << "[PASS] testHumanoidVolumetric3DTurn\n";
}

void testDirectFollowModeNoDetach() {
    // 1. Direct ChaseController lock check across flicks, fast sweeps, and monitor/DPI switches.
    const ChaseProfile profiles[2] = {ChaseProfile::anya(), ChaseProfile::cat()};
    for (int p = 0; p < 2; ++p) {
        ChaseController cc(profiles[p]);
        RectI mon1{0, 0, 1920, 1080};
        RectI mon2{1920, 0, 4480, 1440};
        Vec2 cur{300.0f, 300.0f};
        cc.reset(cur, mon1, 1.0f, 1.0f, {0.0f, 0.0f});

        constexpr float dt = 1.0f / 60.0f;
        float startStride = cc.lastOutput().stridePhase;
        bool sawRun = false;
        Vec2 prev = cur;
        for (int i = 1; i <= 180; ++i) {
            RectI mon = mon1;
            float dpi = 1.0f;
            float quiet = 0.0f;
            if (i == 1) {
                cur = {1500.0f, 600.0f}; // Abrupt 1200px single-frame flick!
            } else if (i <= 70) {
                float u = static_cast<float>(i - 1) * dt;
                cur = {960.0f + 560.0f * std::sin(u * 5.0f), 540.0f + 260.0f * std::sin(u * 10.0f)};
            } else if (i == 71) {
                mon = mon2;
                dpi = 1.5f;
                cur = {2600.0f, 520.0f}; // Cross-monitor DPI switch!
            } else if (i <= 120) {
                mon = mon2;
                dpi = 1.5f;
                cur = {2600.0f + (i - 71) * 14.0f, 520.0f};
            } else {
                mon = mon2;
                dpi = 1.5f;
                quiet = static_cast<float>(i - 120) * dt;
            }
            ChaseInput in{};
            in.cursorPos = cur;
            in.cursorDelta = cur - prev;
            in.cursorSpeed = length2(in.cursorDelta) / dt;
            in.quietSeconds = quiet;
            in.monitorRect = mon;
            in.scale = 1.0f;
            in.dpiScale = dpi;
            in.directFollow = true;
            in.movementLocked = (i == 1); // Must STILL stay locked 1:1!
            ChaseOutput o = cc.step(in, dt);
            prev = cur;

            EXPECT(std::isfinite(o.position.x) && std::isfinite(o.position.y));
            float nd = std::hypot((o.position.x - cur.x) / (profiles[p].focusAvoidRadiusX * dpi),
                                  (o.position.y + profiles[p].bodyCenterOffsetY * dpi - cur.y) / (profiles[p].focusAvoidRadiusY * dpi));
            EXPECT(nd >= 0.94f);
            EXPECT(length2(o.position - cur) <= 190.0f * dpi);
            EXPECT(o.state != ChaseState::PounceAir);
            EXPECT(o.airHeight == 0.0f);
            if (o.state == ChaseState::AccelerateRun) sawRun = true;
            if (i == 180) {
                EXPECT(length2(o.position - o.desiredTarget) < 0.5f);
                EXPECT(o.state == ChaseState::Idle && o.settled && o.atHome);
            }
        }
        EXPECT(sawRun);
        EXPECT(cc.lastOutput().stridePhase > startStride + 0.5f);
    }

    // 1b. Directional relative shift (all 4 cardinals), 180-deg reversal, return-to-rest detour, bottom-edge detour, micro-move stability.
    {
        ChaseProfile prof = ChaseProfile::anya();
        RectI mon{0, 0, 1920, 1080};
        constexpr float dt = 1.0f / 60.0f;
        auto focusDist = [&](Vec2 pos, Vec2 cur) {
            return std::hypot((pos.x - cur.x) / prof.focusAvoidRadiusX,
                              (pos.y + prof.bodyCenterOffsetY - cur.y) / prof.focusAvoidRadiusY);
        };
        auto runSweep = [&](Vec2 start, Vec2 deltaPerFrame, int frames) -> ChaseOutput {
            ChaseController cc(prof);
            Vec2 cur = start;
            cc.reset(cur, mon, 1.0f, 1.0f, {0.0f, 0.0f});
            ChaseOutput o{};
            for (int i = 0; i < frames; ++i) {
                cur += deltaPerFrame;
                ChaseInput in{};
                in.cursorPos = cur;
                in.cursorDelta = deltaPerFrame;
                in.cursorSpeed = length2(deltaPerFrame) / dt;
                in.monitorRect = mon;
                in.directFollow = true;
                o = cc.step(in, dt);
                EXPECT(focusDist(o.position, cur) >= 0.94f);
            }
            return o;
        };

        ChaseOutput r = runSweep({700, 500}, {12.0f, 0.0f}, 36);
        EXPECT(r.position.x < (700.0f + 12.0f * 36) - 0.7f * prof.focusAvoidRadiusX);
        ChaseOutput l = runSweep({1100, 500}, {-12.0f, 0.0f}, 36);
        EXPECT(l.position.x > (1100.0f - 12.0f * 36) + 0.7f * prof.focusAvoidRadiusX);
        ChaseOutput d = runSweep({900, 300}, {0.0f, 12.0f}, 36);
        EXPECT((d.position.y + prof.bodyCenterOffsetY) < (300.0f + 12.0f * 36) - 0.7f * prof.focusAvoidRadiusY);
        ChaseOutput u = runSweep({900, 750}, {0.0f, -12.0f}, 36);
        EXPECT((u.position.y + prof.bodyCenterOffsetY) > (750.0f - 12.0f * 36) + 0.7f * prof.focusAvoidRadiusY);

        // 180-deg reversal detour + return-to-rest detour
        {
            ChaseController cc(prof);
            Vec2 cur{700.0f, 520.0f};
            cc.reset(cur, mon, 1.0f, 1.0f, {0.0f, 0.0f});
            float minNd = 99.0f;
            float maxAbsYDuringReturn = 0.0f;
            ChaseOutput o{};
            for (int i = 0; i < 150; ++i) {
                Vec2 dv{};
                if (i < 30) dv = {12.0f, 0.0f};
                else if (i < 60) dv = {-12.0f, 0.0f};
                else if (i < 85) dv = {12.0f, 0.0f};
                cur += dv;
                ChaseInput in{};
                in.cursorPos = cur;
                in.cursorDelta = dv;
                in.cursorSpeed = length2(dv) / dt;
                in.quietSeconds = (i >= 85) ? (i - 84) * dt : 0.0;
                in.monitorRect = mon;
                in.directFollow = true;
                o = cc.step(in, dt);
                minNd = std::min(minNd, focusDist(o.position, cur));
                if (i >= 85) {
                    maxAbsYDuringReturn = std::max(maxAbsYDuringReturn,
                        std::abs((o.position.y + prof.bodyCenterOffsetY) - cur.y));
                }
            }
            EXPECT(minNd >= 0.94f);
            EXPECT(maxAbsYDuringReturn > 0.65f * prof.focusAvoidRadiusY);
            EXPECT(o.position.x > cur.x && o.position.y > cur.y);
            EXPECT(o.state == ChaseState::Idle && o.atHome && o.settled);
        }

        // Bottom monitor edge detour chooses upper in-bounds arc
        {
            ChaseController cc(prof);
            Vec2 cur{900.0f, 1040.0f};
            cc.reset(cur, mon, 1.0f, 1.0f, {0.0f, 0.0f});
            float minNd = 99.0f;
            float minBodyY = 9999.0f;
            for (int i = 0; i < 110; ++i) {
                Vec2 dv = (i < 30) ? Vec2{12.0f, 0.0f} : Vec2{};
                cur += dv;
                ChaseInput in{};
                in.cursorPos = cur;
                in.cursorDelta = dv;
                in.cursorSpeed = length2(dv) / dt;
                in.quietSeconds = (i >= 30) ? (i - 29) * dt : 0.0;
                in.monitorRect = mon;
                in.directFollow = true;
                ChaseOutput o = cc.step(in, dt);
                minNd = std::min(minNd, focusDist(o.position, cur));
                minBodyY = std::min(minBodyY, o.position.y + prof.bodyCenterOffsetY);
                EXPECT(o.position.y <= mon.bottom - prof.marginBottom + 1.0f);
            }
            EXPECT(minNd >= 0.94f);
            EXPECT(minBodyY < cur.y - 0.5f * prof.focusAvoidRadiusY);
        }

        // Tiny micro-moves stay settled at bottom-right rest
        {
            ChaseController cc(prof);
            Vec2 cur{900.0f, 540.0f};
            cc.reset(cur, mon, 1.0f, 1.0f, {0.0f, 0.0f});
            for (int i = 0; i < 40; ++i) {
                Vec2 dv{(i % 2 == 0) ? 0.4f : -0.4f, 0.0f};
                cur += dv;
                ChaseInput in{};
                in.cursorPos = cur;
                in.cursorDelta = dv;
                in.cursorSpeed = length2(dv) / dt;
                in.monitorRect = mon;
                in.directFollow = true;
                ChaseOutput o = cc.step(in, dt);
                EXPECT(o.position.x > cur.x && o.position.y > cur.y);
            }
        }
    }

    // 2. End-to-end AppController check across cat, dog, toothless, deepseek.
    const char* themeIds[4] = {"cat", "dog", "toothless", "deepseek"};
    for (const char* id : themeIds) {
        ControllerOptions cOpts{};
        cOpts.themeOverride = id;
        cOpts.pngDecoder = platform::decodePngBytes;
        cOpts.registerThemesFn = registerAllThemes;
        AppController ctrl;
        EXPECT(ctrl.init(cOpts));
        ctrl.setFollowMode(FollowMode::Direct);
        ctrl.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {300.0f, 300.0f});

        InputSnapshot s0{};
        s0.cursorPos = {300.0f, 300.0f};
        s0.monitorRect = RectI{0, 0, 1920, 1080};
        s0.dpiScale = 1.0f;
        s0.time = 1.0 / 60.0;
        ctrl.stepAndRender(s0, 1.0 / 60.0);

        InputSnapshot s1 = s0;
        s1.cursorPos = {1300.0f, 700.0f}; // Instant 1000+ px jump!
        s1.delta = {1000.0f, 400.0f};
        s1.velocity = {60000.0f, 24000.0f};
        s1.speed = 64000.0f;
        s1.time = 2.0 / 60.0;
        FrameOutput fo = ctrl.stepAndRender(s1, 1.0 / 60.0);
        Vec2 center{fo.charReq.screenX + fo.charReq.width * 0.5f,
                    fo.charReq.screenY + fo.charReq.height * 0.78f};
        float dFromCur = length2(center - s1.cursorPos);
        std::cout << "[DIRECT] " << id << " dist_after_1000px_jump=" << std::fixed << std::setprecision(1) << dFromCur << "px\n";
        EXPECT(dFromCur < 160.0f);
    }
    std::cout << "[PASS] testDirectFollowModeNoDetach\n";
}

void testChaseTrackingResponsiveness() {
    RectI mon{0, 0, 2560, 1440};
    constexpr float dt = 1.0f / 60.0f;

    // 1. Steady 600 px/s cursor sweep: steady-state lag from desiredTarget stays < 65px.
    const ChaseProfile sweepProfiles[2] = {ChaseProfile::anya(), ChaseProfile::chibiAgent()};
    const char* sweepNames[2] = {"anya", "chibiAgent"};
    for (int p = 0; p < 2; ++p) {
        ChaseController cc(sweepProfiles[p]);
        Vec2 cur{300.0f, 540.0f};
        cc.reset(cur, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        float tailLag = 0.0f;
        for (int i = 0; i < 72; ++i) { // 1.2s
            const Vec2 dv{10.0f, 0.0f}; // 600 px/s
            cur += dv;
            ChaseInput in{};
            in.cursorPos = cur;
            in.cursorDelta = dv;
            in.cursorSpeed = 600.0f;
            in.monitorRect = mon;
            in.allowPounce = false;
            ChaseOutput o = cc.step(in, dt);
            if (i >= 48) {
                tailLag = std::max(tailLag, length2(o.desiredTarget - o.position));
            }
        }
        std::cout << "[TRACK] " << sweepNames[p] << " steady_600pxs_lag=" << std::fixed << std::setprecision(1) << tailLag << "px\n";
        EXPECT(tailLag < 65.0f);
    }

    // 2. Snappy 990px catch-up at 1.0x finishes in < 1.30s.
    {
        ChaseProfile prof = ChaseProfile::anya();
        ChaseController cc(prof);
        Vec2 start{300.0f, 300.0f};
        Vec2 target{1200.0f, 720.0f}; // ~993px
        cc.reset(start, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        float finishTime = 6.0f;
        for (int i = 1; i <= 240; ++i) {
            float t = static_cast<float>(i) * dt;
            ChaseInput in{};
            in.cursorPos = target;
            in.cursorDelta = (i == 1) ? (target - start) : Vec2{};
            in.cursorSpeed = (i == 1) ? 2400.0f : 0.0f;
            in.quietSeconds = t;
            in.monitorRect = mon;
            in.allowPounce = true;
            ChaseOutput o = cc.step(in, dt);
            if (length2(o.desiredTarget - o.position) < 18.0f && o.speed < 45.0f && o.state == ChaseState::Idle) {
                finishTime = t;
                break;
            }
        }
        std::cout << "[TRACK] anya catchup_990px_1x=" << std::fixed << std::setprecision(3) << finishTime << "s\n";
        EXPECT(finishTime < 1.48f);
    }

    // 3. HiDPI + large scale (scale=1.6, dpi=1.5) small 28px move wakes out of Idle within 0.15s.
    {
        ChaseController cc(ChaseProfile::chibiAgent());
        Vec2 cur{800.0f, 600.0f};
        cc.reset(cur, mon, 1.6f, 1.5f, {0.0f, 0.0f});
        bool woke = false;
        for (int i = 0; i < 9; ++i) { // 0.15s
            Vec2 dv = (i == 0) ? Vec2{28.0f, 0.0f} : Vec2{};
            cur += dv;
            ChaseInput in{};
            in.cursorPos = cur;
            in.cursorDelta = dv;
            in.cursorSpeed = length2(dv) / dt;
            in.monitorRect = mon;
            in.scale = 1.6f;
            in.dpiScale = 1.5f;
            ChaseOutput o = cc.step(in, dt);
            if (o.state != ChaseState::Idle) woke = true;
        }
        EXPECT(woke);
    }

    // 4. Direct mode cardinal responsiveness: reaches trailing side within 0.35s (21 frames @ 60Hz).
    {
        ChaseProfile prof = ChaseProfile::anya();
        ChaseController cc(prof);
        Vec2 cur{700.0f, 500.0f};
        cc.reset(cur, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        ChaseOutput o{};
        for (int i = 0; i < 21; ++i) {
            const Vec2 dv{12.0f, 0.0f};
            cur += dv;
            ChaseInput in{};
            in.cursorPos = cur;
            in.cursorDelta = dv;
            in.cursorSpeed = 720.0f;
            in.monitorRect = mon;
            in.directFollow = true;
            o = cc.step(in, dt);
            float nd = std::hypot((o.position.x - cur.x) / prof.focusAvoidRadiusX,
                                  (o.position.y + prof.bodyCenterOffsetY - cur.y) / prof.focusAvoidRadiusY);
            EXPECT(nd >= 0.94f);
        }
        EXPECT(o.position.x < cur.x - 0.7f * prof.focusAvoidRadiusX);
    }
    std::cout << "[PASS] testChaseTrackingResponsiveness\n";
}

void testMemoryHygieneAndLazyResources() {
    // 1. Canvas2D::release() drops buffer memory to 0.
    {
        Canvas2D c(280, 336);
        EXPECT(c.byteSize() == 280u * 336u * 4u);
        c.release();
        EXPECT(c.byteSize() == 0u && c.width() == 0 && c.height() == 0);
    }

    // 2. Re-selecting the legacy DeepSeek sticker keeps a single sprite pack resident.
    //    plus Cat/Toothless multi-variant switching sanity check.
    {
        ThemeRuntimeOptions opts{};
        opts.variantIndex = kLegacyDeepSeekStickerVariant;
        opts.scale = 1.0f;
        opts.pngDecoder = platform::decodePngBytes;
        AgentTheme ds(AgentKind::DeepSeek);
        EXPECT(ds.initialize(opts));
        EXPECT(ds.loadedVariantCount() == 1);
        ds.setVariant(opts.variantIndex);
        EXPECT(ds.loadedVariantCount() == 1);

        opts.variantIndex = 0;
        CatTheme cat;
        EXPECT(cat.initialize(opts));
        cat.setVariant(1);
        cat.setVariant(0);
        DogTheme dog;
        EXPECT(dog.initialize(opts));
        for (int v = 1; v < 5; ++v) dog.setVariant(v);
        dog.setVariant(0);
        ToothlessTheme dragon;
        EXPECT(dragon.initialize(opts));
        dragon.setVariant(1);
        dragon.setVariant(0);
    }

    // 3. SettingsPanel::shutdown() drops canvases & ImGui context.
    {
        ControllerOptions cOpts{};
        cOpts.pngDecoder = platform::decodePngBytes;
        cOpts.registerThemesFn = registerAllThemes;
        AppController ctrl;
        EXPECT(ctrl.init(cOpts));
        ui::SettingsPanel panel;
        EXPECT(panel.init(860, 840, 1.0f));
        EXPECT(panel.isInitialized());
        panel.renderFrame(ctrl, 1.0 / 60.0);
        EXPECT(panel.canvas().byteSize() > 0u);
        panel.shutdown();
        EXPECT(!panel.isInitialized());
        EXPECT(panel.canvas().byteSize() == 0u);
    }

    std::cout << "[PASS] testMemoryHygieneAndLazyResources\n";
}

void testGpuD3D12VolumetricRenderAndBenchmark() {
#ifdef _WIN32
    auto gpuDev = gpu::createPlatformGpuDevice();
    EXPECT(gpuDev != nullptr);
    EXPECT(gpuDev->isAvailable());
    std::cout << "[GPU] backend=" << gpuDev->backendName() << " adapter=" << gpuDev->adapterName() << "\n";
    EXPECT(gpuDev->backendName() == "D3D12");
    EXPECT(!gpuDev->adapterName().empty());

    ThemeRuntimeOptions opts{};
    opts.scale = 1.0f;
    opts.offset = {0.0f, 0.0f};
    opts.pngDecoder = platform::decodePngBytes;

    AgentTheme ds(AgentKind::DeepSeek);
    const float dpi = 1.75f;
    const int cellW = 280;
    const int cellH = 336;
    Canvas2D sheet(cellW * 2, cellH);
    fillBackdrop(sheet, ColorF::fromHex(0xECEEF2));

    {
        opts.variantIndex = kLegacyDeepSeekStickerVariant;
        EXPECT(ds.initialize(opts));
        ds.onMonitorChanged(RectI{0, 0, 3840, 2160}, dpi, {1200.0f, 1000.0f});
        for (int f = 0; f < 16; ++f) {
            InputSnapshot snap{};
            snap.cursorPos = {1200.0f + f * 8.0f, 1000.0f - f * 2.0f};
            snap.delta = {8.0f, -2.0f};
            snap.velocity = {480.0f, -120.0f};
            snap.speed = 495.0f;
            snap.monitorRect = RectI{0, 0, 3840, 2160};
            snap.dpiScale = dpi;
            snap.time = (f + 1) / 60.0;
            ds.update(snap, 1.0 / 60.0);
        }

        gpu::GpuFrameScene scene;
        EXPECT(ds.buildGpuScene(scene, dpi));
        Canvas2D cpuOut(scene.widthPx, scene.heightPx);
        ds.renderCharacter(cpuOut, dpi);
        Canvas2D gpuOut;
        double gpuMs = 0.0;
        EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuOut, &gpuMs));

        PixelStats cpuSt = cpuOut.computeStats(20);
        PixelStats gpuSt = gpuOut.computeStats(20);
        EXPECT(cpuSt.opaqueCount > 1000);
        EXPECT(gpuSt.opaqueCount > 1000);
        double ratio = static_cast<double>(gpuSt.opaqueCount) / static_cast<double>(cpuSt.opaqueCount);
        EXPECT(ratio >= 0.85 && ratio <= 1.15);

        // Verify strict premultiplied alpha invariant (B,G,R <= A) across every GPU pixel.
        const uint8_t* gp = gpuOut.data();
        const size_t totalPx = static_cast<size_t>(gpuOut.width()) * gpuOut.height();
        for (size_t p = 0; p < totalPx; ++p) {
            uint8_t b = gp[p * 4 + 0];
            uint8_t g = gp[p * 4 + 1];
            uint8_t r = gp[p * 4 + 2];
            uint8_t a = gp[p * 4 + 3];
            EXPECT(b <= a && g <= a && r <= a);
        }

        // Composite side-by-side (Left=CPU, Right=D3D12 GPU)
        sheet.drawPbgra(cpuOut.data(), cpuOut.width(), cpuOut.height(),
                        RectF{0.0f, 0.0f, static_cast<float>(cellW), static_cast<float>(cellH)});
        sheet.drawPbgra(gpuOut.data(), gpuOut.width(), gpuOut.height(),
                        RectF{static_cast<float>(cellW), 0.0f, static_cast<float>(cellW * 2), static_cast<float>(cellH)});

        // Measure buildGpuScene CPU cost over 200 frames at 4K@175% DPI
        auto b0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 200; ++k) {
            gpu::GpuFrameScene tmp;
            (void)ds.buildGpuScene(tmp, dpi);
        }
        auto b1 = std::chrono::steady_clock::now();
        double buildAvgMs = std::chrono::duration<double, std::milli>(b1 - b0).count() / 200.0;
        std::cout << "[PERF-GPU@175%] deepseek_legacy_sticker"
                  << " build_cpu_ms=" << std::fixed << std::setprecision(4) << buildAvgMs
                  << " gpu_rb_ms=" << std::setprecision(3) << gpuMs
                  << " opaque_ratio=" << std::setprecision(3) << ratio << "\n";
        EXPECT(buildAvgMs < 0.15);
    }

    EXPECT(sheet.savePng("test_gpu_humanoid_3d.png"));
    printCanvasReport("test_gpu_humanoid_3d", sheet);
    std::cout << "[PASS] testGpuD3D12VolumetricRenderAndBenchmark\n";
#else
    std::cout << "[SKIP] testGpuD3D12VolumetricRenderAndBenchmark (non-Windows)\n";
#endif
}

void testChaseNoOrbitAroundMouse() {
    RectI mon{0, 0, 1920, 1080};
    const Vec2 center{960.0f, 540.0f};
    const ChaseProfile profiles[2] = {ChaseProfile::anya(), ChaseProfile::cat()};
    const char* names[2] = {"anya", "cat"};
    const float radii[2] = {90.0f, 280.0f};
    const float speeds[2] = {1.0f, 2.0f};

    for (int p = 0; p < 2; ++p) {
        const ChaseProfile& prof = profiles[p];
        float worstSweep = 0.0f;
        float worstMinNd = 99.0f;

        // Scenario A: 16 start angles x near/far x 1.0x/2.0x speed.
        for (int ri = 0; ri < 2; ++ri) {
            const float rad = radii[ri];
            for (int si = 0; si < 2; ++si) {
                const float spScale = speeds[si];
                for (int ai = 0; ai < 16; ++ai) {
                    const float ang = static_cast<float>(ai) * (kTau / 16.0f);
                    const Vec2 startPos{
                        center.x + std::cos(ang) * rad,
                        center.y + std::sin(ang) * rad - prof.bodyCenterOffsetY
                    };
                    ChaseController cc(prof);
                    cc.reset(startPos - prof.defaultRestOffset, mon, 1.0f, 1.0f, {0.0f, 0.0f});

                    Vec2 prevRel{
                        cc.lastOutput().position.x - center.x,
                        cc.lastOutput().position.y + prof.bodyCenterOffsetY - center.y
                    };
                    float prevTheta = std::atan2(prevRel.y, prevRel.x);
                    float sumAbsDTheta = 0.0f;
                    float minNd = 99.0f;
                    ChaseOutput o = cc.lastOutput();

                    constexpr int kSteps = 144; // 2.4s @ 60Hz
                    for (int k = 0; k < kSteps; ++k) {
                        ChaseInput in{};
                        in.cursorPos = center;
                        in.cursorDelta = {};
                        in.cursorSpeed = 0.0f;
                        in.quietSeconds = static_cast<double>(k + 1) / 60.0;
                        in.monitorRect = mon;
                        in.scale = 1.0f;
                        in.dpiScale = 1.0f;
                        in.speedScale = spScale;
                        in.allowPounce = true;
                        o = cc.step(in, 1.0f / 60.0f);

                        Vec2 rel{
                            o.position.x - center.x,
                            o.position.y + prof.bodyCenterOffsetY - center.y
                        };
                        float nd = std::hypot(rel.x / prof.focusAvoidRadiusX, rel.y / prof.focusAvoidRadiusY);
                        minNd = std::min(minNd, nd);
                        if (nd > 0.1f) {
                            float th = std::atan2(rel.y, rel.x);
                            sumAbsDTheta += std::abs(angleWrap(th - prevTheta));
                            prevTheta = th;
                        }
                    }

                    const float finalDist = length2(o.desiredTarget - o.position);
                    worstSweep = std::max(worstSweep, sumAbsDTheta);
                    worstMinNd = std::min(worstMinNd, minNd);
                    EXPECT(sumAbsDTheta < kPi * 1.25f);
                    EXPECT(minNd >= 0.94f);
                    EXPECT(finalDist < 14.0f);
                    EXPECT(o.speed < 25.0f);
                    EXPECT(o.state == ChaseState::Idle);
                }
            }
        }

        // Scenario B: local button-to-button cursor micro-moves / clicks.
        {
            ChaseController cc(prof);
            cc.reset(center, mon, 1.0f, 1.0f, {0.0f, 0.0f});
            Vec2 cur = center;
            Vec2 prevRel{
                cc.lastOutput().position.x - cur.x,
                cc.lastOutput().position.y + prof.bodyCenterOffsetY - cur.y
            };
            float prevTheta = std::atan2(prevRel.y, prevRel.x);
            float sumAbsDTheta = 0.0f;

            for (int m = 0; m < 5; ++m) {
                Vec2 stepDelta = (m % 2 == 0) ? Vec2{30.0f, 20.0f} : Vec2{-30.0f, -20.0f};
                // Apply move over 3 frames + 0.25s pause (15 frames).
                for (int f = 0; f < 18; ++f) {
                    Vec2 d = (f < 3) ? (stepDelta / 3.0f) : Vec2{};
                    cur += d;
                    ChaseInput in{};
                    in.cursorPos = cur;
                    in.cursorDelta = d;
                    in.cursorSpeed = length2(d) * 60.0f;
                    in.quietSeconds = (f < 3) ? 0.0 : static_cast<double>(f - 2) / 60.0;
                    in.monitorRect = mon;
                    in.scale = 1.0f;
                    in.dpiScale = 1.0f;
                    in.speedScale = 1.0f;
                    in.allowPounce = true;
                    ChaseOutput o = cc.step(in, 1.0f / 60.0f);

                    Vec2 rel{
                        o.position.x - cur.x,
                        o.position.y + prof.bodyCenterOffsetY - cur.y
                    };
                    float th = std::atan2(rel.y, rel.x);
                    sumAbsDTheta += std::abs(angleWrap(th - prevTheta));
                    prevTheta = th;
                }
            }
            std::cout << "[NO-ORBIT] " << names[p]
                      << " worst_sweep=" << std::fixed << std::setprecision(3) << worstSweep << "rad"
                      << " min_nd=" << worstMinNd
                      << " micro_sweep=" << sumAbsDTheta << "rad\n";
            EXPECT(sumAbsDTheta < kPi * 0.65f);
        }
    }
    std::cout << "[PASS] testChaseNoOrbitAroundMouse\n";
}

#ifdef _WIN32
LRESULT CALLBACK testOverlayWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATEANDEAT;
    if (msg == WM_ERASEBKGND) return 1;
    return DefWindowProcW(w, msg, wp, lp);
}
#endif

void testD3D12OverlayClickThrough() {
#ifdef _WIN32
    auto gpuDev = gpu::createPlatformGpuDevice();
    EXPECT(gpuDev != nullptr);
    EXPECT(gpuDev->isAvailable());

    ThemeRuntimeOptions opts{};
    opts.variantIndex = kLegacyDeepSeekStickerVariant;
    opts.scale = 1.0f;
    opts.offset = {0.0f, 0.0f};
    opts.pngDecoder = platform::decodePngBytes;
    AgentTheme ds(AgentKind::DeepSeek);
    EXPECT(ds.initialize(opts));
    ds.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {440.0f, 420.0f});
    InputSnapshot snap{};
    snap.cursorPos = {440.0f, 420.0f};
    snap.monitorRect = RectI{0, 0, 1920, 1080};
    snap.dpiScale = 1.0f;
    snap.time = 1.0 / 60.0;
    ds.update(snap, 1.0 / 60.0);

    gpu::GpuFrameScene scene;
    EXPECT(ds.buildGpuScene(scene, 1.0f));
    EXPECT(scene.widthPx > 0 && scene.heightPx > 0);

    HINSTANCE inst = GetModuleHandleW(nullptr);
    struct ClsCase { const wchar_t* name; WNDPROC proc; bool checkNcHitTest; };
    const ClsCase cases[2] = {
        {L"AnimatedCursor.TestOverlayDefault", DefWindowProcW, false},
        {L"AnimatedCursor.TestOverlayClickThrough", testOverlayWndProc, true}
    };

    for (const auto& c : cases) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = c.proc;
        wc.hInstance = inst;
        wc.lpszClassName = c.name;
        EXPECT(RegisterClassExW(&wc) != 0);

        auto surf = gpuDev->createOverlaySurface(inst, c.name, false);
        EXPECT(surf != nullptr);
        if (surf) {
            EXPECT(surf->presentScene(scene, 360, 320, true));
            HWND hwnd = static_cast<HWND>(surf->nativeHandle());
            EXPECT(hwnd != nullptr);
            if (hwnd) {
                const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
                const LONG_PTR required = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP |
                                          WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
                EXPECT((ex & required) == required);

                MSG msg;
                for (int i = 0; i < 32 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); ++i) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }

                const POINT center{360 + scene.widthPx / 2, 320 + scene.heightPx / 2};
                HWND hit = WindowFromPoint(center);
                EXPECT(hit != hwnd);
                if (c.checkNcHitTest) {
                    LRESULT ht = SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(center.x, center.y));
                    EXPECT(ht == HTTRANSPARENT);
                }
            }
            surf.reset();
        }
        UnregisterClassW(c.name, inst);
    }

    std::cout << "[PASS] testD3D12OverlayClickThrough\n";
#else
    std::cout << "[SKIP] testD3D12OverlayClickThrough (non-Windows)\n";
#endif
}

void testGpuD3D12SettingsUiAndSwitching() {
#ifdef _WIN32
    auto gpuDev = gpu::createPlatformGpuDevice();
    EXPECT(gpuDev != nullptr);
    EXPECT(gpuDev->isAvailable());

    ControllerOptions cOpts{};
    cOpts.themeOverride = "deepseek";
    cOpts.pngDecoder = platform::decodePngBytes;
    cOpts.registerThemesFn = registerAllThemes;
    AppController ctrl;
    EXPECT(ctrl.init(cOpts));
    ctrl.setGpuBackendActive(true, "D3D12");

    auto countBrightTextPx = [](const Canvas2D& c) -> size_t {
        const uint8_t* p = c.data();
        const size_t n = static_cast<size_t>(c.width()) * c.height();
        size_t cnt = 0;
        for (size_t i = 0; i < n; ++i) {
            if (p[i * 4 + 0] > 180 && p[i * 4 + 1] > 180 && p[i * 4 + 2] > 180) ++cnt;
        }
        return cnt;
    };

    auto countWhiteBoxPx = [](const Canvas2D& c) -> size_t {
        // Count saturated pure-white rectangle pixels (would indicate missing font atlas!).
        const uint8_t* p = c.data();
        const int w = c.width(), h = c.height();
        size_t solidRuns = 0;
        for (int y = 0; y < h; ++y) {
            int run = 0;
            for (int x = 0; x < w; ++x) {
                const uint8_t* px = p + (static_cast<size_t>(y) * w + x) * 4;
                if (px[0] >= 250 && px[1] >= 250 && px[2] >= 250) {
                    if (++run >= 24) ++solidRuns;
                } else {
                    run = 0;
                }
            }
        }
        return solidRuns;
    };

    auto computeMeanAbsDiff = [](const Canvas2D& a, const Canvas2D& b) -> double {
        if (a.width() != b.width() || a.height() != b.height()) return 255.0;
        const size_t n = a.byteSize();
        const uint8_t* pa = a.data();
        const uint8_t* pb = b.data();
        double sum = 0.0;
        for (size_t i = 0; i < n; ++i) {
            sum += std::abs(static_cast<int>(pa[i]) - static_cast<int>(pb[i]));
        }
        return sum / static_cast<double>(std::max<size_t>(1, n));
    };

    ui::SettingsPanel panel;
    EXPECT(panel.init(860, 840, 1.0f));

    // Reference CPU render at 1x
    panel.renderFrame(ctrl, 1.0 / 60.0);
    panel.renderFrame(ctrl, 1.0 / 60.0);
    const Canvas2D cpuRef = panel.canvas();

    // D3D12 render at 1.0x, 1.5x, and 2.0x (4K CJK atlas stress > 2 MB ring half!)
    struct ScaleCase { int w, h; float s; const char* saveName; };
    const ScaleCase cases[3] = {
        {860,  840,  1.0f, "test_gpu_settings_ui.png"},
        {1290, 1260, 1.5f, nullptr},
        {1720, 1680, 2.0f, "test_gpu_settings_ui_4k.png"}
    };

    for (const auto& sc : cases) {
        panel.setUiScale(sc.s);
        panel.onResize(sc.w, sc.h);
        panel.invalidateRendererTextures();
        ImDrawData* dd = nullptr;
        Canvas2D gpuOut;
        double gpuMs = 0.0;
        // Warm 2 frames so ImGui finishes growing/updating dynamic CJK font atlas.
        for (int f = 0; f < 3; ++f) {
            panel.buildFrame(ctrl, 1.0 / 60.0, dd);
            EXPECT(dd != nullptr);
            EXPECT(gpuDev->renderImGuiToCanvasForTest(
                dd, &panel.previewCanvas(), ui::SettingsPanel::previewTextureId(),
                0xFF1C1923u, gpuOut, &gpuMs));
        }
        EXPECT(gpuOut.width() == sc.w && gpuOut.height() == sc.h);
        size_t bright = countBrightTextPx(gpuOut);
        size_t whiteRuns = countWhiteBoxPx(gpuOut);
        std::cout << "[GPU-UI] " << sc.w << "x" << sc.h << " scale=" << sc.s
                  << " bright_px=" << bright << " white_runs=" << whiteRuns
                  << " gpu_rb_ms=" << std::fixed << std::setprecision(2) << gpuMs << "\n";
        EXPECT(bright > 400);
        EXPECT(whiteRuns < 200);
        if (sc.s == 1.0f) {
            double mad = computeMeanAbsDiff(gpuOut, cpuRef);
            std::cout << "[GPU-UI] 1x vs CPU mean_abs_diff=" << std::fixed << std::setprecision(2) << mad << "\n";
            EXPECT(mad < 14.0);
        }
        if (sc.saveName) {
            EXPECT(gpuOut.savePng(sc.saveName));
        }
    }

    // GPU -> CPU -> GPU renderer switch check (must never produce blank/solid-box font glyphs!)
    panel.setUiScale(1.0f);
    panel.onResize(860, 840);
    panel.invalidateRendererTextures();
    panel.renderFrame(ctrl, 1.0 / 60.0);
    const size_t cpuAfterSwitchBright = countBrightTextPx(panel.canvas());
    const size_t cpuAfterSwitchWhite = countWhiteBoxPx(panel.canvas());
    const double switchMad = computeMeanAbsDiff(panel.canvas(), cpuRef);
    std::cout << "[GPU->CPU] bright_px=" << cpuAfterSwitchBright
              << " white_runs=" << cpuAfterSwitchWhite
              << " mad_vs_ref=" << std::fixed << std::setprecision(2) << switchMad << "\n";
    EXPECT(cpuAfterSwitchBright > 400);
    EXPECT(cpuAfterSwitchWhite < 200);
    EXPECT(switchMad < 6.0);

    // Switch back CPU -> GPU
    panel.invalidateRendererTextures();
    ImDrawData* ddBack = nullptr;
    Canvas2D gpuBack;
    panel.buildFrame(ctrl, 1.0 / 60.0, ddBack);
    EXPECT(ddBack != nullptr);
    EXPECT(gpuDev->renderImGuiToCanvasForTest(
        ddBack, &panel.previewCanvas(), ui::SettingsPanel::previewTextureId(),
        0xFF1C1923u, gpuBack, nullptr));
    EXPECT(countBrightTextPx(gpuBack) > 400);
    EXPECT(countWhiteBoxPx(gpuBack) < 200);

    panel.shutdown();
    std::cout << "[PASS] testGpuD3D12SettingsUiAndSwitching\n";
#else
    std::cout << "[SKIP] testGpuD3D12SettingsUiAndSwitching (non-Windows)\n";
#endif
}

void testDeepSeekAnimatedFigure() {
    AgentTheme fish(AgentKind::DeepSeek);
    ThemeRuntimeOptions opts{};
    opts.pngDecoder = platform::decodePngBytes;
    EXPECT(fish.initialize(opts));
    InputSnapshot in{};
    in.cursorPos = {410, 300};
    fish.onMonitorChanged(in.monitorRect, 1, in.cursorPos);
    auto step = [&] {
        in.time += 1.0 / 60.0;
        fish.update(in, 1.0 / 60.0);
    };
    step();
    const auto req = fish.characterLayerRequest();
    EXPECT(req.visible && req.pixelsDirty);
    gpu::GpuFrameScene scene;
    EXPECT(fish.buildGpuScene(scene, 1) && scene.meshes3D.size() == 1);
    if (scene.meshes3D.empty()) return;
    const auto pose = scene.meshes3D.front().boneMatrices;
    EXPECT(scene.meshes3D.front().boneCount == 18);
    uint64_t hashes[4]{};
    unsigned tri[4]{};
    Canvas2D sheet(req.width * 4, req.height);
    fillBackdrop(sheet, ColorF::fromHex(0x253657));
    for (int i = 0; i < 4; ++i) {
        // Compare the exact same animation sample, changing only the visible groups.
        fish.setCosplay("", i % 2 ? "basin" : "", i >= 2 ? "none" : "");
        EXPECT(fish.buildGpuScene(scene, 1) && scene.meshes3D.size() == 1);
        if (scene.meshes3D.empty()) return;
        const auto& mesh = scene.meshes3D.front();
        EXPECT(mesh.boneMatrices == pose);
        bool hair = false, face = false, steel = false;
        for (const auto& part : mesh.submeshes) {
            tri[i] += part.indexCount / 3;
            hair |= part.toonMaterial == gpu::ToonMaterial::Hair;
            face |= part.toonMaterial == gpu::ToonMaterial::Skin && part.texW > 0;
            steel |= part.toonMaterial == gpu::ToonMaterial::Metal && part.baseColor[2] > part.baseColor[0] * 0.9f;
        }
        EXPECT(hair && face && steel == bool(i % 2));
        Canvas2D canvas(req.width, req.height);
        fish.renderCharacter(canvas, 1);
        const auto bounds = canvas.computeStats(100);
        EXPECT(bounds.opaqueCount > 2500 && bounds.minX > 0 && bounds.minY > 0);
        EXPECT(bounds.maxX < canvas.width() - 1 && bounds.maxY < canvas.height() - 1);
        hashes[i] = canvas.pixelHash();
        for (int j = 0; j < i; ++j) EXPECT(hashes[i] != hashes[j]);
        const float x = float(i * req.width);
        sheet.drawPbgra(canvas.data(), req.width, req.height, {x, 0, x + req.width, float(req.height)});
    }
    EXPECT(tri[0] > tri[2] && tri[1] > tri[3] && tri[0] - tri[2] == tri[1] - tri[3]);
    EXPECT(sheet.savePng("sheet_deepseek_animated.png"));
    for (int i = 0; i < 75; ++i) step();
    EXPECT(fish.buildGpuScene(scene, 1));
    if (scene.meshes3D.empty()) return;
    const auto& idle = scene.meshes3D.front();
    EXPECT(idle.boneMatrices != pose);
    EXPECT(std::any_of(idle.submeshes.begin(), idle.submeshes.end(),
                       [](const auto& part) { return part.morphedVertices != nullptr; }));
    fish.setVariant(kStaticDeepSeekVariant);
    step();
    EXPECT(!fish.buildGpuScene(scene, 1));
    fish.setVariant(0);
    step();
    EXPECT(fish.buildGpuScene(scene, 1));

    // Switch from sticker to an unavailable model without touching installed files.
    ControllerOptions fallback{};
    fallback.variantOverride = kLegacyDeepSeekStickerVariant;
    fallback.pngDecoder = platform::decodePngBytes;
    fallback.registerThemesFn = [](ThemeRegistry& reg) {
        auto spec = makeDeepSeekSpec();
        spec.variants[0].model3dRelPath = "figure/missing.glb";
        reg.registerBuiltin(HumanoidTheme(spec).metadata(), [spec] { return std::make_unique<HumanoidTheme>(spec); });
    };
    AppController ctrl;
    EXPECT(ctrl.init(fallback));
    ctrl.setVariant(0);
    EXPECT(ctrl.activeMeta().variants[0].isStatic && !ctrl.activeMeta().variants[0].isModel3D);
    EXPECT(ctrl.stepFrame(in, 1.0 / 60.0, true).charReq.visible);
    EXPECT(ctrl.charCanvas().computeStats(100).opaqueCount > 3000);
    std::cout << "[PASS] testDeepSeekAnimatedFigure\n";
}


void testDeepSeekStaticFigure() {
    ControllerOptions options{};
    options.themeOverride = "deepseek";
    options.variantOverride = kStaticDeepSeekVariant;
    options.sizeOverride = 1.0f;
    options.pngDecoder = platform::decodePngBytes;
    options.registerThemesFn = registerAllThemes;
    AppController ctrl;
    EXPECT(ctrl.init(options));
    EXPECT(ctrl.config().variantIndex == kStaticDeepSeekVariant);
    InputSnapshot in{};
    in.cursorPos = {410, 300};
    constexpr double dt = 1.0 / 120.0;
    auto frame = [&]() {
        in.time += dt;
        return ctrl.stepFrame(in, dt, true);
    };

    Canvas2D sheet(880, 364);
    fillBackdrop(sheet, ColorF::fromHex(0xF1F3FA));
    sheet.fillRoundedRect({0, 234, 880, 364}, 0, 0, ColorF::fromHex(0x242A40));
    uint64_t hashes[4]{};
    for (int i = 0; i < 4; ++i) {
        ctrl.setCosplay("", i % 2 ? "basin" : "", i >= 2 ? "none" : "");
        for (int dpi = 2; dpi >= 1; --dpi) {
            in.dpiScale = static_cast<float>(dpi);
            const auto output = frame();
            EXPECT(output.charReq.visible && output.charReq.pixelsDirty);
            EXPECT(!output.propReq.visible);
            const auto& image = ctrl.charCanvas();
            const auto bounds = image.computeStats(100);
            EXPECT(bounds.opaqueCount > static_cast<size_t>(3000 * dpi * dpi));
            EXPECT(bounds.minX > 0 && bounds.minY > 0);
            EXPECT(bounds.maxX < image.width() - 1 && bounds.maxY < image.height() - 1);
            const float x = i * 220.0f + (220.0f - image.width()) * 0.5f;
            const float y = (dpi == 2 ? 117.0f : 299.0f) - image.height() * 0.5f;
            sheet.drawPbgra(image.data(), image.width(), image.height(),
                            {x, y, x + image.width(), y + image.height()});
            if (dpi == 1) hashes[i] = image.pixelHash();
        }
        for (int j = 0; j < i; ++j) EXPECT(hashes[i] != hashes[j]);
    }
    EXPECT(sheet.savePng("sheet_deepseek_figure.png"));
    ctrl.resetCosplay();
    const auto before = frame().charReq;
    EXPECT(before.pixelsDirty && ctrl.charCanvas().pixelHash() == hashes[0]);
    in.cursorPos = in.cursorPos + Vec2{155, -80};
    in.leftClicked = in.dragging = true;
    in.wheelDeltaY = 120;
    const auto after = frame();
    EXPECT(!after.charReq.pixelsDirty && !after.propReq.visible);
    EXPECT(after.charReq.screenX == before.screenX + 155 && after.charReq.screenY == before.screenY - 80);
    EXPECT(ctrl.charCanvas().pixelHash() == hashes[0]);
    in.leftClicked = in.dragging = false;
    in.wheelDeltaY = 0;
    ctrl.setOffset({-30.0f, 11.0f});
    const auto shifted = frame().charReq;
    EXPECT(shifted.screenX == after.charReq.screenX - 30 && shifted.screenY == after.charReq.screenY + 11);
    ctrl.setScale(1.5f);
    in.cursorPos = {-1, 1079};
    in.dpiScale = 1.75f;
    in.monitorRect = {-1920, 0, 0, 1080};
    ctrl.onMonitorChanged(in.monitorRect, in.dpiScale, in.cursorPos);
    const auto edge = frame().charReq;
    EXPECT(edge.pixelsDirty && edge.width > before.width);
    EXPECT(edge.screenX + ctrl.charCanvas().width() <= in.monitorRect.right);
    EXPECT(edge.screenY + ctrl.charCanvas().height() <= in.monitorRect.bottom);
    ctrl.setVariant(kLegacyDeepSeekStickerVariant);
    EXPECT(frame().charReq.visible);
    ctrl.setVariant(kStaticDeepSeekVariant);
    EXPECT(frame().charReq.pixelsDirty);
    EXPECT(!frame().charReq.pixelsDirty);
    std::cout << "[PASS] testDeepSeekStaticFigure\n";
}

void testCosplayStationOutfitAndHeadwear() {
    // 1. Catalog & config round-trip persistence
    const auto& cat = cosplayCatalog();
    EXPECT(cat.size() == 1);
    EXPECT(normalizeCosplayId("deepseek", "deepseek", true).empty());
    EXPECT(normalizeCosplayId("deepseek", "basin", true) == "basin");
    EXPECT(normalizeCosplayId("deepseek", "basin", false).empty());
    EXPECT(normalizeAppendageId("deepseek", "basin").empty());
    for (const char* headwear : {"", "none", "basin"}) {
        auto tmp = std::filesystem::temp_directory_path() / "animated_cursor_cosplay_cfg.ini";
        AppConfig a;
        a.themeId = "deepseek";
        a.cosplayHeadwear = headwear;
        a.cosplayAppendage = "none";
        EXPECT(a.save(tmp));
        AppConfig b;
        EXPECT(b.load(tmp));
        EXPECT(b.themeId == "deepseek");
        EXPECT(b.cosplayHeadwear == headwear);
        EXPECT(b.cosplayAppendage == "none");
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
    }

    // 2. Verify DeepSeek sprite splits cleanly into head, outfit, headwear, and tail.
    const int cellW = 160;
    const int cellH = 192;
    Canvas2D sheet(cellW * 4, cellH);
    fillBackdrop(sheet, ColorF::fromHex(0xECEEF2));

    auto drawRawInCell = [&](int col, const RgbaImage& img) {
        if (!img.valid()) return;
        float fit = std::min(static_cast<float>(cellW - 14) / static_cast<float>(img.width),
                             static_cast<float>(cellH - 14) / static_cast<float>(img.height));
        float dw = img.width * fit;
        float dh = img.height * fit;
        float dx = col * cellW + (cellW - dw) * 0.5f;
        float dy = (cellH - dh) - 6.0f;
        sheet.drawPbgra(img.pbgra.data(), img.width, img.height, RectF{dx, dy, dx + dw, dy + dh}, 1.0f, false);
    };

    RgbaImage raw, crown;
    EXPECT(loadWardrobePoseImage("deepseek", "hd", HumanoidPose::Idle, 0, platform::decodePngBytes, raw));
    EXPECT(loadWardrobePoseImage("deepseek", "hd", HumanoidPose::Action, 0, platform::decodePngBytes, crown));
    SplitCharacterLayers layers = splitCharacterSprite(raw, "deepseek", false, crown.valid() ? &crown : nullptr);
    EXPECT(layers.headFace.hasOpaquePixels());
    EXPECT(layers.outfit.hasOpaquePixels());
    EXPECT(layers.headwear.hasOpaquePixels());
    EXPECT(layers.tail.hasOpaquePixels());
    drawRawInCell(0, layers.headwear);
    drawRawInCell(1, layers.outfit);

    // Idle contains the basin, Action contains the unobstructed headband.
    // A legacy "none" selection must still look exactly like the new default.
    auto compose = [&](HumanoidPose pose, std::string_view headwear) {
        CosplayComposeParams params{"deepseek", "", headwear, "", pose, 0, false};
        const auto& source = pose == HumanoidPose::Action ? crown : raw;
        return composeCosplayImage(source, nullptr, &raw, &crown, params);
    };
    RgbaImage noBasin = compose(HumanoidPose::Idle, "");
    EXPECT(noBasin.hasOpaquePixels());
    EXPECT(noBasin.pbgra != raw.pbgra);
    EXPECT(compose(HumanoidPose::Idle, "none").pbgra == noBasin.pbgra);
    EXPECT(compose(HumanoidPose::Idle, "basin").pbgra == raw.pbgra);
    EXPECT(compose(HumanoidPose::Action, "").pbgra == crown.pbgra);
    EXPECT(compose(HumanoidPose::Action, "basin").pbgra != crown.pbgra);
    drawRawInCell(2, noBasin);

    for (const char* headwear : {"", "basin"}) {
        CosplayComposeParams params{"deepseek", "", headwear, "", HumanoidPose::Idle, 0, false};
        auto withTail = composeCosplayLayered(raw, nullptr, nullptr, nullptr, &crown, params);
        EXPECT(withTail.tail.hasOpaquePixels());
        params.appendageId = "none";
        auto hidden = composeCosplayLayered(raw, nullptr, nullptr, nullptr, &crown, params);
        EXPECT(hidden.mainBody.hasOpaquePixels());
        EXPECT(!hidden.tail.hasOpaquePixels());
    }
    CosplayComposeParams cpNoTail{"deepseek", "", "", "none", HumanoidPose::Idle, 0, false};
    RgbaImage noTail = composeCosplayImage(raw, nullptr, nullptr, &crown, cpNoTail);
    EXPECT(noTail.hasOpaquePixels());
    drawRawInCell(3, noTail);

    EXPECT(sheet.savePng("sheet_cosplay_station.png"));
    printCanvasReport("sheet_cosplay_station", sheet);

    // 3. End-to-end accessory toggle + GPU volumetric scene check
    ThemeRuntimeOptions opts{};
    opts.variantIndex = kLegacyDeepSeekStickerVariant; // HD sticker with headband and tail
    opts.scale = 1.0f;
    opts.pngDecoder = platform::decodePngBytes;
    AgentTheme ds(AgentKind::DeepSeek);
    EXPECT(ds.initialize(opts));
    ds.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
    Canvas2D baseCanvas(160, 192);
    ds.renderCharacter(baseCanvas, 1.0f);
    const uint64_t baseHash = baseCanvas.pixelHash();

    ds.setCosplay("", "basin", "none");
    Canvas2D strippedCanvas(160, 192);
    ds.renderCharacter(strippedCanvas, 1.0f);
    EXPECT(strippedCanvas.hasAnyOpaquePixel());
    EXPECT(strippedCanvas.pixelHash() != baseHash);

#ifdef _WIN32
    auto gpuDev = gpu::createPlatformGpuDevice();
    EXPECT(gpuDev != nullptr && gpuDev->isAvailable());
    gpu::GpuFrameScene scene;
    EXPECT(ds.buildGpuScene(scene, 1.0f));
    Canvas2D gpuCos;
    EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuCos, nullptr));
    EXPECT(gpuCos.hasAnyOpaquePixel());
#endif
    std::cout << "[PASS] testCosplayStationOutfitAndHeadwear\n";
}

namespace {

int countEnclosedHeadHoles(const uint8_t* pbgra, int w, int h, uint8_t alphaThresh = 32,
                           int* outFirstX = nullptr, int* outFirstY = nullptr,
                           float maxYFrac = 0.48f) {
    if (!pbgra || w <= 0 || h <= 0) return 0;
    int minX = w, minY = h, maxX = -1, maxY = -1;
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = pbgra + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x) {
            if (row[x * 4 + 3] >= alphaThresh) {
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
            }
        }
    }
    if (maxX <= minX || maxY <= minY) return 0;

    std::vector<uint8_t> ext(static_cast<size_t>(w) * h, 0u);
    std::queue<int> q;
    auto push = [&](int x, int y) {
        if (x < 0 || x >= w || y < 0 || y >= h) return;
        int idx = y * w + x;
        if (ext[idx] || pbgra[idx * 4 + 3] >= alphaThresh) return;
        ext[idx] = 1u;
        q.push(idx);
    };
    for (int x = 0; x < w; ++x) { push(x, 0); push(x, h - 1); }
    for (int y = 0; y < h; ++y) { push(0, y); push(w - 1, y); }
    while (!q.empty()) {
        int cur = q.front(); q.pop();
        int x = cur % w, y = cur / w;
        push(x - 1, y); push(x + 1, y); push(x, y - 1); push(x, y + 1);
    }

    const int contentW = maxX - minX + 1;
    const int contentH = maxY - minY + 1;
    const int y0 = minY + static_cast<int>(contentH * 0.16f);
    const int y1 = minY + static_cast<int>(contentH * maxYFrac);
    const int x0 = minX + static_cast<int>(contentW * 0.18f);
    const int x1 = maxX - static_cast<int>(contentW * 0.18f);
    int maxComp = 0;
    std::vector<uint8_t> vis(static_cast<size_t>(w) * h, 0u);
    for (int y = std::max(0, y0); y <= std::min(h - 1, y1); ++y) {
        for (int x = std::max(0, x0); x <= std::min(w - 1, x1); ++x) {
            int idx = y * w + x;
            if (vis[idx] || ext[idx] || pbgra[idx * 4 + 3] >= alphaThresh) continue;
            int cnt = 0;
            std::queue<int> cq;
            vis[idx] = 1u;
            cq.push(idx);
            while (!cq.empty()) {
                int c = cq.front(); cq.pop();
                ++cnt;
                int cx = c % w, cy = c / w;
                constexpr int dxs[4] = {-1, 1, 0, 0};
                constexpr int dys[4] = {0, 0, -1, 1};
                for (int k = 0; k < 4; ++k) {
                    int nx = cx + dxs[k], ny = cy + dys[k];
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                    int ni = ny * w + nx;
                    if (!vis[ni] && !ext[ni] && pbgra[ni * 4 + 3] < alphaThresh) {
                        vis[ni] = 1u;
                        cq.push(ni);
                    }
                }
            }
            if (cnt > maxComp) {
                maxComp = cnt;
                if (outFirstX) *outFirstX = x;
                if (outFirstY) *outFirstY = y;
            }
        }
    }
    return (maxComp >= 6) ? maxComp : 0;
}

double computeMeanAbsDiff(const Canvas2D& a, const Canvas2D& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.width() <= 0 || a.height() <= 0) {
        return 999.0;
    }
    const size_t n = static_cast<size_t>(a.width()) * a.height() * 4;
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        sum += std::abs(static_cast<int>(a.data()[i]) - static_cast<int>(b.data()[i]));
    }
    return sum / static_cast<double>(n);
}

} // namespace

void testNoHeadTransparentCutoutHoles() {
    struct Combo { int var; const char* hw; const char* app; };
    const Combo combos[] = {
        {kLegacyDeepSeekStickerVariant, "",      ""},
        {kLegacyDeepSeekStickerVariant, "basin", ""},
        {kLegacyDeepSeekStickerVariant, "",      "none"},
        {kLegacyDeepSeekStickerVariant, "basin", "none"}
    };

    ThemeRuntimeOptions opts{};
    opts.scale = 1.0f;
    opts.bodyType = BodyType::Standard;
    opts.pngDecoder = platform::decodePngBytes;

#ifdef _WIN32
    auto gpuDev = gpu::createPlatformGpuDevice();
    EXPECT(gpuDev != nullptr && gpuDev->isAvailable());
#endif

    for (const auto& cb : combos) {
        opts.variantIndex = cb.var;
        opts.cosplayOutfit.clear();
        opts.cosplayHeadwear = cb.hw;
        opts.cosplayAppendage = cb.app;
        AgentTheme theme(AgentKind::DeepSeek);
        EXPECT(theme.initialize(opts));
        theme.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});

        const float yaws[3] = {-1.2f, 0.0f, 1.2f};
        const float pitches[2] = {-0.34f, 0.34f};
        const float maxYF = 0.48f;
        for (float yaw : yaws) {
            for (float pitch : pitches) {
                Canvas2D c(200, 224);
                theme.renderTurnSample(c, cb.var, yaw, pitch,
                                       (std::abs(yaw) > 0.5f) ? ChaseState::AccelerateRun : ChaseState::Idle,
                                       1.0f, {100.0f, 188.0f}, 1.0f, 1.0f);
                int hx = 0, hy = 0;
                int holes = countEnclosedHeadHoles(c.data(), c.width(), c.height(), 32, &hx, &hy, maxYF);
                if (holes > 0) {
                    std::cerr << "[HEAD-HOLE] var=" << cb.var
                              << " hw=" << cb.hw << " app=" << cb.app
                              << " yaw=" << yaw << " pitch=" << pitch
                              << " holes=" << holes << " first=(" << hx << "," << hy << ")\n";
                }
                EXPECT(holes == 0);
            }
        }

#ifdef _WIN32
        InputSnapshot snap{};
        snap.cursorPos = {380.0f, 440.0f};
        snap.monitorRect = RectI{0, 0, 1920, 1080};
        snap.dpiScale = 1.0f;
        for (int f = 0; f < 10; ++f) {
            snap.time = (f + 1) / 60.0;
            theme.update(snap, 1.0 / 60.0);
        }
        gpu::GpuFrameScene scene;
        EXPECT(theme.buildGpuScene(scene, 1.0f));
        Canvas2D gpuOut;
        EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
        int hx = 0, hy = 0;
        int gpuHoles = countEnclosedHeadHoles(gpuOut.data(), gpuOut.width(), gpuOut.height(), 32, &hx, &hy, maxYF);
        if (gpuHoles > 0) {
            std::cerr << "[HEAD-HOLE-GPU] var=" << cb.var
                      << " hw=" << cb.hw << " app=" << cb.app
                      << " holes=" << gpuHoles << " first=(" << hx << "," << hy << ")\n";
        }
        EXPECT(gpuHoles == 0);
#endif
    }
    std::cout << "[PASS] testNoHeadTransparentCutoutHoles\n";
}

void testScrollWheelSomersaultAndSpin() {
    // 0. Reversed vertical somersault helper, unified axis tie-break & FIFO horizontal wheel dedup.
    EXPECT(somersaultDeltaFromWheelY(-120) > 0);
    EXPECT(somersaultDeltaFromWheelY(120) < 0);
    EXPECT(somersaultDeltaFromWheelY(0) == 0);
    EXPECT(resolveWheelAxis(0, 0) == WheelDominantAxis::None);
    EXPECT(resolveWheelAxis(120, 120) == WheelDominantAxis::Vertical);
    EXPECT(resolveWheelAxis(15, 120) == WheelDominantAxis::Horizontal);
    EXPECT(resolveWheelAxis(120, 15) == WheelDominantAxis::Vertical);
    {
        HorizontalWheelDedup dedup;
        // Hook -> Raw within 30ms deduplicates to single +120.
        EXPECT(dedup.acceptFromHook(120, false, 1.000) == 120);
        EXPECT(dedup.acceptFromRaw(120, 1.005) == 0);
        // Raw -> Hook within 30ms deduplicates to single -120.
        EXPECT(dedup.acceptFromRaw(-120, 1.050) == -120);
        EXPECT(dedup.acceptFromHook(-120, false, 1.055) == 0);
        // Rapid 3-tick free-spin burst emits exact +360 across both sources.
        int sum = 0;
        sum += dedup.acceptFromHook(120, false, 2.000);
        sum += dedup.acceptFromRaw(120, 2.002);
        sum += dedup.acceptFromHook(120, false, 2.006);
        sum += dedup.acceptFromRaw(120, 2.008);
        sum += dedup.acceptFromHook(120, false, 2.012);
        sum += dedup.acceptFromRaw(120, 2.015);
        EXPECT(sum == 360);
        // Varying high-res deltas & direction reversal match exact FIFO partner without overwriting.
        int varSum = 0;
        varSum += dedup.acceptFromHook(15, false, 2.500);
        varSum += dedup.acceptFromHook(30, false, 2.503);
        varSum += dedup.acceptFromHook(-120, false, 2.506);
        varSum += dedup.acceptFromRaw(15, 2.508);
        varSum += dedup.acceptFromRaw(30, 2.510);
        varSum += dedup.acceptFromRaw(-120, 2.512);
        EXPECT(varSum == -75);
        // Software-injected event bypasses dedup unconditionally.
        EXPECT(dedup.acceptFromRaw(120, 3.000) == 120);
        EXPECT(dedup.acceptFromHook(120, true, 3.002) == 120);
        // Events beyond 30ms window are accepted independently.
        EXPECT(dedup.acceptFromHook(120, false, 4.000) == 120);
        EXPECT(dedup.acceptFromRaw(120, 4.050) == 120);
    }

    auto stepWheel = [&](ITheme& theme, int wy, int wx, int legacyW, int frames, Canvas2D& outCanvas,
                         double& outHzAfter) {
        theme.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {600.0f, 500.0f});
        InputSnapshot base{};
        base.cursorPos = {600.0f, 500.0f};
        base.monitorRect = RectI{0, 0, 1920, 1080};
        base.dpiScale = 1.0f;
        for (int i = 0; i < 4; ++i) {
            base.time = (i + 1) / 60.0;
            theme.update(base, 1.0 / 60.0);
        }
        InputSnapshot trig = base;
        trig.time = 5.0 / 60.0;
        trig.wheelDeltaY = wy;
        trig.wheelDeltaX = wx;
        trig.wheelDelta = legacyW;
        theme.update(trig, 1.0 / 60.0);

        for (int i = 0; i < frames; ++i) {
            InputSnapshot s = base;
            s.time = (6 + i) / 60.0;
            theme.update(s, 1.0 / 60.0);
        }
        LayerRequest req = theme.characterLayerRequest();
        outCanvas.resize(req.width, req.height);
        outCanvas.clear();
        theme.renderCharacter(outCanvas, 1.0f);
        outHzAfter = theme.recommendedHz(120);
    };

    ThemeRuntimeOptions wheelOpts{};
    wheelOpts.scale = 1.0f;
    wheelOpts.pngDecoder = platform::decodePngBytes;

    // 1. Directionality & axis separation across the legacy DeepSeek sticker, Cat, Dog and Toothless.
    auto checkTheme = [&](std::function<std::unique_ptr<ITheme>()> factory, int variant = 0) {
        ThemeRuntimeOptions opts = wheelOpts;
        opts.variantIndex = variant;
        Canvas2D cUp, cDn, cRt, cLt, cLeg, cIdle;
        double hzMid = 0.0, hzSettled = 0.0;
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 0, 0, 0, 8, cIdle, hzSettled); }
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 120, 0, 0, 8, cUp, hzMid); }
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, -120, 0, 0, 8, cDn, hzMid); }
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 0, 120, 0, 8, cRt, hzMid); }
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 0, -120, 0, 8, cLt, hzMid); }
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 0, 0, 120, 8, cLeg, hzMid); }
        EXPECT(cUp.pixelHash() != cIdle.pixelHash());
        EXPECT(cUp.pixelHash() != cDn.pixelHash());
        EXPECT(cRt.pixelHash() != cLt.pixelHash());
        EXPECT(cUp.pixelHash() != cRt.pixelHash());
        EXPECT(cLeg.pixelHash() == cUp.pixelHash());
        EXPECT(hzMid >= 119.0);

        Canvas2D cEnd;
        double hzEnd = 0.0;
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 120, 0, 0, 120, cEnd, hzEnd); }
        EXPECT(hzEnd < 120.0);
    };
    checkTheme([]() { return std::make_unique<AgentTheme>(AgentKind::DeepSeek); }, kLegacyDeepSeekStickerVariant);
    checkTheme([]() { return std::make_unique<CatTheme>(); });
    checkTheme([]() { return std::make_unique<DogTheme>(); });
    checkTheme([]() { return std::make_unique<ToothlessTheme>(); });

    // 1b. Small high-res side-wheel deltas (wx=15), tilt-wheel crosstalk (wx=120, wy=15), and exact ties (wx=wy=120).
    auto checkSmallAndCrosstalk = [&](std::function<std::unique_ptr<ITheme>()> factory, int variant = 0) {
        ThemeRuntimeOptions opts = wheelOpts;
        opts.variantIndex = variant;
        Canvas2D cIdle, cSmallRt, cRt, cCross, cUp, cTie;
        double hzIdle = 0.0, hzSmall = 0.0, hzRt = 0.0, hzCross = 0.0, hzUp = 0.0, hzTie = 0.0;
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 0, 0, 0, 8, cIdle, hzIdle); }
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 0, 15, 0, 8, cSmallRt, hzSmall); }
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 0, 120, 0, 8, cRt, hzRt); }
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 15, 120, 0, 8, cCross, hzCross); }
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 120, 0, 0, 8, cUp, hzUp); }
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 120, 120, 0, 8, cTie, hzTie); }
        EXPECT(cSmallRt.pixelHash() != cIdle.pixelHash());
        EXPECT(hzSmall >= 119.0);
        EXPECT(cCross.pixelHash() == cRt.pixelHash());
        EXPECT(hzCross >= 119.0);
        EXPECT(cTie.pixelHash() == cUp.pixelHash());
    };
    checkSmallAndCrosstalk([]() { return std::make_unique<AgentTheme>(AgentKind::DeepSeek); }, kLegacyDeepSeekStickerVariant);
    checkSmallAndCrosstalk([]() { return std::make_unique<CatTheme>(); });
    checkSmallAndCrosstalk([]() { return std::make_unique<DogTheme>(); });
    checkSmallAndCrosstalk([]() { return std::make_unique<ToothlessTheme>(); });
    {
        std::vector<uint8_t> tmpGlbBytes;
        EXPECT(buildProceduralTestGlb(tmpGlbBytes));
        auto tmpGlbPath = std::filesystem::temp_directory_path() / "ac_wheel_proc_test.glb";
        {
            std::ofstream ofs(tmpGlbPath, std::ios::binary);
            ofs.write(reinterpret_cast<const char*>(tmpGlbBytes.data()), static_cast<std::streamsize>(tmpGlbBytes.size()));
        }
        checkSmallAndCrosstalk([&]() { return std::make_unique<Model3DTheme>(tmpGlbPath, "m3d_test", "M3D"); });
        std::error_code ec;
        std::filesystem::remove(tmpGlbPath, ec);
    }

    // 2. Contact sheet: sheet_scroll_wheel.png (4 rows x 7 angles) + zero clipping check.
    AgentTheme ds(AgentKind::DeepSeek);
    wheelOpts.variantIndex = kLegacyDeepSeekStickerVariant;
    wheelOpts.bodyType = BodyType::Chibi;
    EXPECT(ds.initialize(wheelOpts));
    const int cw = 180, ch = 204;
    Canvas2D sheet(cw * 7, ch * 4);
    fillBackdrop(sheet, ColorF::fromHex(0xECEEF2));
    for (int r = 0; r < 4; ++r) {
        const float dir = (r == 0 || r == 2) ? 1.0f : -1.0f;
        const bool isFlip = (r < 2);
        for (int c = 0; c < 7; ++c) {
            const float u = static_cast<float>(c) / 6.0f;
            const float ang = u * kTau * dir;
            Canvas2D cell(cw, ch);
            ds.renderWheelSample(cell, wheelOpts.variantIndex, isFlip ? ang : 0.0f, isFlip ? 0.0f : ang, dir,
                                 {cw * 0.5f, ch * 0.87f}, 1.0f, 1.0f);
            PixelStats st = cell.computeStats(24);
            EXPECT(st.opaqueCount > 400);
            EXPECT(st.minY > 0 && st.maxY < ch - 1);
            sheet.drawPbgra(cell.data(), cw, ch,
                            RectF{static_cast<float>(c * cw), static_cast<float>(r * ch),
                                  static_cast<float>((c + 1) * cw), static_cast<float>((r + 1) * ch)});
        }
    }
    EXPECT(sheet.savePng("sheet_scroll_wheel.png"));
    printCanvasReport("sheet_scroll_wheel", sheet);

#ifdef _WIN32
    // Verify GPU volumetric rendering handles active somersault flip cleanly.
    auto gpuDev = gpu::createPlatformGpuDevice();
    EXPECT(gpuDev != nullptr && gpuDev->isAvailable());
    ds.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {600.0f, 500.0f});
    InputSnapshot trig{};
    trig.cursorPos = {600.0f, 500.0f};
    trig.monitorRect = RectI{0, 0, 1920, 1080};
    trig.dpiScale = 1.0f;
    trig.wheelDeltaY = 120;
    trig.time = 0.02;
    ds.update(trig, 1.0 / 60.0);
    trig.wheelDeltaY = 0;
    for (int i = 0; i < 10; ++i) {
        trig.time = 0.02 + (i + 1) / 60.0;
        ds.update(trig, 1.0 / 60.0);
    }
    gpu::GpuFrameScene scene;
    EXPECT(ds.buildGpuScene(scene, 1.0f));
    Canvas2D gpuOut;
    EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
    EXPECT(gpuOut.hasAnyOpaquePixel());
#endif
    std::cout << "[PASS] testScrollWheelSomersaultAndSpin\n";
}

void testBodyTypeProportionWarp() {
    // 1. INI round-trip for body_type
    {
        auto tmpIni = std::filesystem::temp_directory_path() / "ac_body_type_test.ini";
        AppConfig cfg;
        EXPECT(cfg.bodyType == BodyType::Chibi);
        cfg.bodyType = BodyType::Mini;
        EXPECT(cfg.save(tmpIni));
        AppConfig loaded;
        EXPECT(loaded.load(tmpIni));
        EXPECT(loaded.bodyType == BodyType::Mini);
        std::error_code ec;
        std::filesystem::remove(tmpIni, ec);
    }

    // 2. Contact sheet: legacy DeepSeek sticker x 3 body types
    const BodyType types[3] = {BodyType::Standard, BodyType::Chibi, BodyType::Mini};
    const int cw = 192, ch = 204;
    Canvas2D sheet(cw * 3, ch);
    fillBackdrop(sheet, ColorF::fromHex(0xECEEF2));

#ifdef _WIN32
    auto gpuDev = gpu::createPlatformGpuDevice();
    EXPECT(gpuDev != nullptr && gpuDev->isAvailable());
#endif

    {
        uint64_t hashes[3]{};
        for (int c = 0; c < 3; ++c) {
            ThemeRuntimeOptions opts{};
            opts.variantIndex = kLegacyDeepSeekStickerVariant;
            opts.scale = 1.0f;
            opts.bodyType = types[c];
            opts.pngDecoder = platform::decodePngBytes;
            AgentTheme theme(AgentKind::DeepSeek);
            EXPECT(theme.initialize(opts));
            theme.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
            InputSnapshot snap{};
            snap.cursorPos = {500.0f, 500.0f};
            snap.monitorRect = RectI{0, 0, 1920, 1080};
            snap.dpiScale = 1.0f;
            snap.time = 1.0 / 60.0;
            theme.update(snap, 1.0 / 60.0);

            Canvas2D cpuOut(cw, ch);
            theme.renderCharacter(cpuOut, 1.0f);
            hashes[c] = cpuOut.pixelHash();
            PixelStats st = cpuOut.computeStats(24);
            EXPECT(st.opaqueCount > 800);
            EXPECT(st.minX > 0 && st.maxX < cw - 1 && st.minY > 0 && st.maxY < ch - 1);

#ifdef _WIN32
            {
                gpu::GpuFrameScene scene;
                EXPECT(theme.buildGpuScene(scene, 1.0f));
                Canvas2D gpuOut;
                EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
                Canvas2D cpuMatch(scene.widthPx, scene.heightPx);
                theme.renderCharacter(cpuMatch, 1.0f);
                const PixelStats cs = cpuMatch.computeStats(20);
                const PixelStats gs = gpuOut.computeStats(20);
                const double ratio = static_cast<double>(gs.opaqueCount) / std::max<size_t>(1, cs.opaqueCount);
                const double mad = computeMeanAbsDiff(cpuMatch, gpuOut);
                std::cout << "[BODY-PARITY] type=" << c << " ratio=" << std::fixed << std::setprecision(3) << ratio
                          << " mad=" << std::setprecision(2) << mad << "\n";
                EXPECT(ratio >= 0.85 && ratio <= 1.15);
                EXPECT(mad < 5.0);
            }
#endif
            sheet.drawPbgra(cpuOut.data(), cw, ch,
                            RectF{static_cast<float>(c * cw), 0.0f,
                                  static_cast<float>((c + 1) * cw), static_cast<float>(ch)});
        }
        EXPECT(hashes[0] != hashes[1] && hashes[1] != hashes[2]);
    }
    EXPECT(sheet.savePng("sheet_body_types.png"));
    printCanvasReport("sheet_body_types", sheet);
    std::cout << "[PASS] testBodyTypeProportionWarp\n";
}

void testDeepSeekLive2DAndComponentPhysics() {
#ifdef _WIN32
    auto gpuDev = gpu::createPlatformGpuDevice();
    EXPECT(gpuDev != nullptr && gpuDev->isAvailable());
#endif

    // 1. Legacy DeepSeek sticker contact sheet (5 poses) + head hole check
    const int cw = 188, ch = 204;
    Canvas2D liveSheet(cw * 5, ch);
    fillBackdrop(liveSheet, ColorF::fromHex(0xECEEF2));
    struct PoseEntry { HumanoidExpr expr; ChaseState loco; };
    const PoseEntry poses[5] = {
        {HumanoidExpr::Normal,   ChaseState::Idle},
        {HumanoidExpr::Excited,  ChaseState::Idle},
        {HumanoidExpr::Normal,   ChaseState::AccelerateRun},
        {HumanoidExpr::Normal,   ChaseState::PounceAir},
        {HumanoidExpr::Sleep,    ChaseState::Idle}
    };
    {
        ThemeRuntimeOptions opts{};
        opts.variantIndex = kLegacyDeepSeekStickerVariant;
        opts.scale = 1.0f;
        opts.bodyType = BodyType::Chibi;
        opts.pngDecoder = platform::decodePngBytes;
        AgentTheme ds(AgentKind::DeepSeek);
        EXPECT(ds.initialize(opts));
        ds.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
        HumanoidTheme& dsBase = ds;
        for (int p = 0; p < 5; ++p) {
            Canvas2D cell(cw, ch);
            dsBase.renderStateSample(cell, poses[p].expr, opts.variantIndex, {cw * 0.5f, ch * 0.87f}, 1.0f, 0.45f, 1.0f,
                                     poses[p].loco, 0.8f, (p == 3) ? 12.0f : 0.0f, 1.0f);
            PixelStats st = cell.computeStats(24);
            EXPECT(st.opaqueCount > 600);
            if (poses[p].expr != HumanoidExpr::Sleep) {
                int hx = 0, hy = 0;
                int holes = countEnclosedHeadHoles(cell.data(), cell.width(), cell.height(), 32, &hx, &hy, 0.48f);
                if (holes > 0) {
                    std::cerr << "[HD-HOLE] pose=" << p
                              << " holes=" << holes << " first=(" << hx << "," << hy << ")\n";
                }
                EXPECT(holes == 0);
            }
            liveSheet.drawPbgra(cell.data(), cw, ch,
                                RectF{static_cast<float>(p * cw), 0.0f,
                                      static_cast<float>((p + 1) * cw), static_cast<float>(ch)});
        }
#ifdef _WIN32
        InputSnapshot snap{};
        snap.cursorPos = {500.0f, 500.0f};
        snap.monitorRect = RectI{0, 0, 1920, 1080};
        snap.dpiScale = 1.0f;
        snap.time = 0.05;
        ds.update(snap, 1.0 / 60.0);
        gpu::GpuFrameScene scene;
        EXPECT(ds.buildGpuScene(scene, 1.0f));
        Canvas2D gpuOut;
        EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
        EXPECT(countEnclosedHeadHoles(gpuOut.data(), gpuOut.width(), gpuOut.height(), 32, nullptr, nullptr, 0.48f) == 0);
#endif
    }
    EXPECT(liveSheet.savePng("sheet_deepseek_live2d.png"));
    printCanvasReport("sheet_deepseek_live2d", liveSheet);

    // 2. Verify legacy "none" headwear with hidden tail
    {
        ThemeRuntimeOptions opts{};
        opts.variantIndex = kLegacyDeepSeekStickerVariant;
        opts.scale = 1.0f;
        opts.cosplayHeadwear = "none";
        opts.cosplayAppendage = "none";
        opts.pngDecoder = platform::decodePngBytes;
        AgentTheme ds(AgentKind::DeepSeek);
        EXPECT(ds.initialize(opts));
        ds.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
        Canvas2D c(cw, ch);
        static_cast<HumanoidTheme&>(ds).renderStateSample(
            c, HumanoidExpr::Normal, opts.variantIndex, {cw * 0.5f, ch * 0.87f}, 1.0f, 0.25f);
        EXPECT(c.computeStats(24).opaqueCount > 800);
        EXPECT(countEnclosedHeadHoles(c.data(), cw, ch, 32) == 0);
    }

    // 3. Idle and Action use opposite source headwear. Check all four combinations on both.
    struct AppCombo { const char* hw; const char* app; };
    const AppCombo appCombos[4] = {
        {"",     ""},
        {"basin", ""},
        {"",     "none"},
        {"basin", "none"}
    };
    Canvas2D appSheet(cw * 4, ch * 2);
    fillBackdrop(appSheet, ColorF::fromHex(0xECEEF2));
    uint64_t hashesByPose[2][4]{};
    for (int i = 0; i < 4; ++i) {
        const auto& ac = appCombos[i];
        ThemeRuntimeOptions cosOpts{};
        cosOpts.variantIndex = kLegacyDeepSeekStickerVariant;
        cosOpts.scale = 1.0f;
        cosOpts.cosplayHeadwear = ac.hw;
        cosOpts.cosplayAppendage = ac.app;
        cosOpts.pngDecoder = platform::decodePngBytes;
        AgentTheme cosT(AgentKind::DeepSeek);
        EXPECT(cosT.initialize(cosOpts));
        cosT.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
        for (int row = 0; row < 2; ++row) {
            Canvas2D cosC(cw, ch);
            const auto expr = row == 0 ? HumanoidExpr::Normal : HumanoidExpr::Excited;
            static_cast<HumanoidTheme&>(cosT).renderStateSample(
                cosC, expr, cosOpts.variantIndex, {cw * 0.5f, ch * 0.87f}, 1.0f, 0.25f);
            EXPECT(cosC.computeStats(24).opaqueCount > 800);
            hashesByPose[row][i] = cosC.pixelHash();
            for (int prev = 0; prev < i; ++prev) EXPECT(hashesByPose[row][i] != hashesByPose[row][prev]);
            EXPECT(countEnclosedHeadHoles(cosC.data(), cw, ch, 32) == 0);
            appSheet.drawPbgra(cosC.data(), cw, ch,
                               RectF{float(i * cw), float(row * ch), float((i + 1) * cw), float((row + 1) * ch)});
        }
    }
    EXPECT(appSheet.savePng("sheet_component_appendages.png"));
    printCanvasReport("sheet_component_appendages", appSheet);

    // 4. Real-time hair and tail physics time strip + CPU<->D3D12 parity
    Canvas2D physSheet(cw * 6, ch);
    fillBackdrop(physSheet, ColorF::fromHex(0xECEEF2));
    {
        ThemeRuntimeOptions opts{};
        opts.variantIndex = kLegacyDeepSeekStickerVariant;
        opts.scale = 1.0f;
        opts.bodyType = BodyType::Chibi;
        opts.pngDecoder = platform::decodePngBytes;
        AgentTheme theme(AgentKind::DeepSeek);
        EXPECT(theme.initialize(opts));
        theme.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});

        std::vector<uint64_t> hashes;
        for (int f = 0; f < 36; ++f) {
            InputSnapshot snap{};
            snap.monitorRect = RectI{0, 0, 1920, 1080};
            snap.dpiScale = 1.0f;
            snap.time = (f + 1) / 60.0;
            // Drive happy click bounce + soft cursor sway to excite tail wag, wing flap, and hair ripple.
            snap.cursorPos = {500.0f + std::sin(static_cast<float>(snap.time * 4.5)) * 120.0f, 500.0f};
            if (f == 1) snap.leftClicked = true;
            theme.update(snap, 1.0 / 60.0);

            if (f % 6 == 0) {
                const int col = f / 6;
                LayerRequest req = theme.characterLayerRequest();
                Canvas2D cpuC(req.width, req.height);
                theme.renderCharacter(cpuC, 1.0f);
                hashes.push_back(cpuC.pixelHash());
                float fit = std::min(static_cast<float>(cw) / std::max(1, req.width),
                                     static_cast<float>(ch) / std::max(1, req.height));
                float dw = req.width * fit;
                float dh = req.height * fit;
                physSheet.drawPbgra(cpuC.data(), req.width, req.height,
                                    RectF{col * cw + (cw - dw) * 0.5f, ch - dh,
                                          col * cw + (cw + dw) * 0.5f, static_cast<float>(ch)});

#ifdef _WIN32
                if (col == 3) {
                    gpu::GpuFrameScene scene;
                    EXPECT(theme.buildGpuScene(scene, 1.0f));
                    std::cout << "[ARTICULATED-GPU] deepseek_legacy_sticker"
                              << " sprites=" << scene.sprites.size()
                              << " meshes2D=" << scene.meshes2D.size() << "\n";
                    EXPECT(scene.sprites.size() + scene.meshes2D.size() >= 2);
                    Canvas2D gpuOut;
                    EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
                    Canvas2D cpuMatch(scene.widthPx, scene.heightPx);
                    theme.renderCharacter(cpuMatch, 1.0f);
                    const PixelStats cs = cpuMatch.computeStats(20);
                    const PixelStats gs = gpuOut.computeStats(20);
                    const double ratio = static_cast<double>(gs.opaqueCount) / std::max<size_t>(1, cs.opaqueCount);
                    const double mad = computeMeanAbsDiff(cpuMatch, gpuOut);
                    std::cout << "[PHYS-PARITY] deepseek_legacy_sticker ratio=" << std::fixed << std::setprecision(3)
                              << ratio << " mad=" << std::setprecision(2) << mad << "\n";
                    EXPECT(ratio >= 0.86 && ratio <= 1.12);
                    // GPU renders 4-node curved SpringChain2D sub-layers while CPU fallback uses rigid pivot rotation.
                    EXPECT(mad < 6.0);
                }
#endif
            }
        }
        int distinct = 0;
        for (size_t i = 1; i < hashes.size(); ++i) {
            if (hashes[i] != hashes[0]) ++distinct;
        }
        EXPECT(distinct >= 3);
    }
    EXPECT(physSheet.savePng("sheet_hair_tail_physics.png"));
    printCanvasReport("sheet_hair_tail_physics", physSheet);
    std::cout << "[PASS] testDeepSeekLive2DAndComponentPhysics\n";
}

void testChaseUpperLeftNoOscillationAndCorners() {
    RectI mon{0, 0, 1920, 1080};
    constexpr float dt = 1.0f / 60.0f;
    const ChaseProfile profiles[6] = {
        ChaseProfile::cat(), ChaseProfile::dog(), ChaseProfile::toothless(),
        ChaseProfile::anya(), ChaseProfile::chibiAgent(), ChaseProfile::slime()
    };
    const char* names[6] = {"cat", "dog", "toothless", "anya", "chibiAgent", "slime"};

    // 1. Exact reproduction of the old ~3.8 Hz upper-left limit cycle after non-teleport move down-right.
    for (int p = 0; p < 6; ++p) {
        ChaseController cc(profiles[p]);
        Vec2 cur{700.0f, 360.0f};
        cc.reset(cur, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        int xSignFlips = 0;
        int prevSign = 0;
        ChaseOutput last{};
        for (int i = 0; i < 220; ++i) {
            Vec2 dv = (i < 16) ? Vec2{14.0f, 20.0f} : Vec2{};
            cur += dv;
            ChaseInput in{};
            in.cursorPos = cur;
            in.cursorDelta = dv;
            in.cursorSpeed = length2(dv) / dt;
            in.quietSeconds = (i >= 16) ? (i - 15) * dt : 0.0;
            in.monitorRect = mon;
            in.scale = 1.0f;
            in.dpiScale = 1.0f;
            in.allowPounce = true;
            last = cc.step(in, dt);
            if (i >= 45 && std::abs(last.velocity.x) > 35.0f) {
                int sgn = (last.velocity.x >= 0.0f) ? 1 : -1;
                if (prevSign != 0 && sgn != prevSign) ++xSignFlips;
                prevSign = sgn;
            }
        }
        std::cout << "[ARCH-C] " << names[p] << " upper_left_flips=" << xSignFlips
                  << " final_dist=" << std::fixed << std::setprecision(1)
                  << length2(last.desiredTarget - last.position) << "px\n";
        EXPECT(xSignFlips <= 2);
        EXPECT(last.state == ChaseState::Idle && last.atHome);
    }

    // 2. Top-left (90,115) and all 4 corners in BOTH Chase and Direct modes.
    const Vec2 corners[4] = {{90.0f, 115.0f}, {1830.0f, 115.0f}, {90.0f, 990.0f}, {1830.0f, 990.0f}};
    for (int mode = 0; mode < 2; ++mode) {
        const bool direct = (mode == 1);
        for (Vec2 c : corners) {
            ChaseController cc(ChaseProfile::anya());
            cc.reset({960.0f, 540.0f}, mon, 1.0f, 1.0f, {0.0f, 0.0f});
            int lateFlips = 0;
            int prevSign = 0;
            Vec2 cur{960.0f, 540.0f};
            ChaseOutput o{};
            for (int i = 0; i < 200; ++i) {
                Vec2 next = (i < 24) ? lerp2({960.0f, 540.0f}, c, static_cast<float>(i + 1) / 24.0f) : c;
                Vec2 dv = next - cur;
                cur = next;
                ChaseInput in{};
                in.cursorPos = cur;
                in.cursorDelta = dv;
                in.cursorSpeed = length2(dv) / dt;
                in.quietSeconds = (i >= 24) ? (i - 23) * dt : 0.0;
                in.monitorRect = mon;
                in.directFollow = direct;
                in.allowPounce = !direct;
                o = cc.step(in, dt);
                EXPECT(std::isfinite(o.position.x) && std::isfinite(o.position.y));
                EXPECT(o.position.x >= mon.left && o.position.x <= mon.right);
                EXPECT(o.position.y >= mon.top && o.position.y <= mon.bottom);
                if (i >= 110 && std::abs(o.velocity.x) > 40.0f) {
                    int sgn = (o.velocity.x >= 0.0f) ? 1 : -1;
                    if (prevSign != 0 && sgn != prevSign) ++lateFlips;
                    prevSign = sgn;
                }
            }
            EXPECT(lateFlips <= 1);
            EXPECT(o.state == ChaseState::Idle && o.speed < 20.0f);
        }
    }

    // 3. Monotonic rightward start from rest (zero backward retreat).
    {
        ChaseController cc(ChaseProfile::anya());
        Vec2 cur{600.0f, 500.0f};
        cc.reset(cur, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        float startX = cc.lastOutput().position.x;
        float minX = startX;
        for (int i = 0; i < 18; ++i) {
            Vec2 dv{10.0f, 0.0f};
            cur += dv;
            ChaseInput in{};
            in.cursorPos = cur;
            in.cursorDelta = dv;
            in.cursorSpeed = 600.0f;
            in.monitorRect = mon;
            in.allowPounce = false;
            ChaseOutput o = cc.step(in, dt);
            minX = std::min(minX, o.position.x);
        }
        EXPECT(minX >= startX - 2.0f);
    }

    // 4. Proactive radial CBF dodge on 600 px/s cursor sweep toward stationary pet.
    {
        ChaseProfile prof = ChaseProfile::anya();
        ChaseController cc(prof);
        Vec2 cur{500.0f, 500.0f};
        cc.reset(cur, mon, 1.0f, 1.0f, {0.0f, 0.0f});
        Vec2 petBody{cc.lastOutput().position.x, cc.lastOutput().position.y + prof.bodyCenterOffsetY};
        float minNd = 99.0f;
        for (int i = 0; i < 40; ++i) {
            Vec2 toPet = petBody - cur;
            Vec2 dv = toPet * (10.0f / std::max(1e-3f, length2(toPet))); // 600 px/s toward pet!
            cur += dv;
            ChaseInput in{};
            in.cursorPos = cur;
            in.cursorDelta = dv;
            in.cursorSpeed = 600.0f;
            in.monitorRect = mon;
            in.allowPounce = false;
            ChaseOutput o = cc.step(in, dt);
            float nd = std::hypot((o.position.x - cur.x) / prof.focusAvoidRadiusX,
                                  (o.position.y + prof.bodyCenterOffsetY - cur.y) / prof.focusAvoidRadiusY);
            minNd = std::min(minNd, nd);
        }
        EXPECT(minNd >= 0.94f);
    }
    std::cout << "[PASS] testChaseUpperLeftNoOscillationAndCorners\n";
}

void testToothlessCatGradeMotion() {
    ThemeRuntimeOptions opts{};
    opts.variantIndex = 0;
    opts.scale = 1.0f;
    ToothlessTheme tl;
    EXPECT(tl.initialize(opts));
    tl.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {600.0f, 500.0f});

    // Verify lifecycle progression: Idle -> Sit (1.2s) -> Sleep (3.2s) -> Wait doesn't wake -> Move wakes.
    constexpr double dt = 1.0 / 60.0;
    const int cw = 260, ch = 260;
    Canvas2D sheet(cw * 6, ch);
    fillBackdrop(sheet, ColorF::fromHex(0xECEEF2));
    double t = 0.0;
    auto capture = [&](int col) {
        LayerRequest req = tl.characterLayerRequest();
        Canvas2D c(req.width, req.height);
        tl.renderCharacter(c, 1.0f);
        EXPECT(c.computeStats(24).opaqueCount > 600);
        sheet.drawPbgra(c.data(), req.width, req.height,
                        RectF{static_cast<float>(col * cw), 0.0f,
                              static_cast<float>((col + 1) * cw), static_cast<float>(ch)});
    };

    InputSnapshot snap{};
    snap.monitorRect = RectI{0, 0, 1920, 1080};
    snap.dpiScale = 1.0f;
    snap.cursorPos = {600.0f, 500.0f};
    // Run frame 0..10: Idle
    for (int i = 0; i < 10; ++i) { t += dt; snap.time = t; tl.update(snap, dt); }
    capture(0);
    // Quiet 1.5s: Sit
    for (int i = 0; i < 90; ++i) { t += dt; snap.time = t; tl.update(snap, dt); }
    capture(1);
    // Quiet to 3.8s: Sleep
    for (int i = 0; i < 140; ++i) { t += dt; snap.time = t; tl.update(snap, dt); }
    EXPECT(tl.recommendedHz(120) <= 20.0);
    capture(2);
    // Wait cursor while sleeping MUST NOT wake Toothless!
    snap.semanticCursor = CursorSemantic::Wait;
    for (int i = 0; i < 20; ++i) { t += dt; snap.time = t; tl.update(snap, dt); }
    EXPECT(tl.recommendedHz(120) <= 20.0);
    // Wheel roll burst -> continuous wheel drive wakes & spins
    snap.semanticCursor = CursorSemantic::Arrow;
    snap.wheelDeltaY = 120;
    t += dt; snap.time = t; tl.update(snap, dt);
    snap.wheelDeltaY = 0;
    for (int i = 0; i < 10; ++i) { t += dt; snap.time = t; tl.update(snap, dt); }
    EXPECT(tl.recommendedHz(120) >= 60.0);
    capture(3);
    // Horizontal wheel spin
    snap.wheelDeltaX = 120;
    t += dt; snap.time = t; tl.update(snap, dt);
    snap.wheelDeltaX = 0;
    for (int i = 0; i < 10; ++i) { t += dt; snap.time = t; tl.update(snap, dt); }
    capture(4);
    // Fast chase sprint
    snap.cursorPos = {1100.0f, 520.0f};
    snap.delta = {500.0f, 20.0f};
    snap.speed = 3000.0f;
    t += dt; snap.time = t; tl.update(snap, dt);
    snap.delta = {};
    snap.speed = 0.0f;
    for (int i = 0; i < 12; ++i) { t += dt; snap.time = t; tl.update(snap, dt); }
    capture(5);

    EXPECT(sheet.savePng("sheet_toothless_catgrade.png"));
    printCanvasReport("sheet_toothless_catgrade", sheet);
    std::cout << "[PASS] testToothlessCatGradeMotion\n";
}

void testDogBreedsAndMotion() {
    ThemeRuntimeOptions opts{};
    opts.variantIndex = 0;
    opts.scale = 1.0f;
    DogTheme dog;
    EXPECT(dog.initialize(opts));
    dog.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {600.0f, 500.0f});

    // 1. Verify all 5 breeds render distinct, crisp images across Idle/Run/Bark/HappyPet/Sleep.
    constexpr int kBreedCount = static_cast<int>(DogBreed::Count);
    const ColorF sheetBg = ColorF::fromHex(0xECEEF2);
    const DogBreed breeds[kBreedCount] = {DogBreed::Samoyed, DogBreed::Shiba, DogBreed::Golden, DogBreed::Corgi, DogBreed::Husky};
    const DogState states[5] = {DogState::Idle, DogState::Run, DogState::Bark, DogState::HappyPet, DogState::Sleep};
    const float yaws[5] = {-0.45f, 1.05f, -0.35f, -0.22f, -0.55f};
    const float times[5] = {0.20f, 0.35f, 0.30f, 0.35f, 0.50f};

    {
        const int cw = 180, ch = 180;
        Canvas2D sheet(cw * 5, ch * kBreedCount);
        fillBackdrop(sheet, sheetBg);
        uint64_t idleHashes[kBreedCount]{};
        for (int r = 0; r < kBreedCount; ++r) {
            for (int c = 0; c < 5; ++c) {
                Canvas2D cell(cw, ch);
                DogSampleParams sp{};
                sp.state = states[c];
                sp.breed = breeds[r];
                sp.timeSec = times[c];
                sp.yawRad = yaws[c];
                sp.origin = {cw * 0.5f, ch * 0.72f};
                sp.scale = 1.05f;
                dog.renderStateSample(cell, sp);
                EXPECT(cell.computeStats(24).opaqueCount > 500);
                if (c == 0) idleHashes[r] = cell.pixelHash();
                sheet.drawPbgra(cell.data(), cw, ch,
                                RectF{static_cast<float>(c * cw), static_cast<float>(r * ch),
                                      static_cast<float>((c + 1) * cw), static_cast<float>((r + 1) * ch)});
            }
        }
        for (int i = 0; i < kBreedCount; ++i) {
            for (int j = i + 1; j < kBreedCount; ++j) EXPECT(idleHashes[i] != idleHashes[j]);
        }
        EXPECT(sheet.savePng("sheet_dog.png"));
        printCanvasReport("sheet_dog", sheet);
    }

    // 2. 2.5x zoomed close-up verification sheet (3x2): all 5 breeds Idle + Golden HappyPet & 3D Tennis Ball.
    {
        const int cw = 380, ch = 400;
        Canvas2D sheet(cw * 3, ch * 2);
        fillBackdrop(sheet, sheetBg);
        struct DogCloseCase { int col, row; ColorF badge; DogBreed breed; DogState st; float yaw, yFrac; bool withBall; };
        const DogCloseCase cases[6] = {
            {0, 0, ColorF::fromHex(0x4DA6F6), DogBreed::Samoyed, DogState::Idle,     -0.38f, 0.74f, false},
            {1, 0, ColorF::fromHex(0xD8782C), DogBreed::Shiba,   DogState::Idle,     -0.38f, 0.74f, false},
            {2, 0, ColorF::fromHex(0xF0BE60), DogBreed::Golden,  DogState::Idle,     -0.38f, 0.74f, false},
            {0, 1, ColorF::fromHex(0xE69440), DogBreed::Corgi,   DogState::Idle,     -0.38f, 0.76f, false},
            {1, 1, ColorF::fromHex(0x22A5D8), DogBreed::Husky,   DogState::Idle,     -0.38f, 0.74f, false},
            {2, 1, ColorF::fromHex(0x9FD23A), DogBreed::Golden,  DogState::HappyPet, -0.18f, 0.76f, true}
        };
        for (int i = 0; i < 6; ++i) {
            const auto& cs = cases[i];
            const float x0 = cs.col * static_cast<float>(cw);
            const float y0 = cs.row * static_cast<float>(ch);
            Path2D card;
            card.addRoundedRect({x0 + 8.0f, y0 + 8.0f, x0 + cw - 8.0f, y0 + ch - 8.0f}, 14.0f);
            sheet.fillPath(card, ColorF::fromHex(0xE1E5EC));
            drawCandidateBadgeLocal(sheet, {x0 + 22.0f, y0 + 22.0f}, static_cast<char>('1' + i), cs.badge);
            DogSampleParams sp{};
            sp.state = cs.st;
            sp.breed = cs.breed;
            sp.timeSec = 0.30f;
            sp.yawRad = cs.yaw;
            sp.origin = {x0 + cw * (cs.withBall ? 0.39f : 0.50f), y0 + ch * cs.yFrac};
            sp.scale = cs.withBall ? 1.95f : 2.50f;
            dog.renderStateSample(sheet, sp);
            if (cs.withBall) {
                dog.renderTennisBallSample(sheet, {x0 + cw * 0.76f, y0 + ch * 0.74f}, 1.9f, 1.0f);
            }
        }
        EXPECT(sheet.savePng("sheet_dog_closeup.png"));
        printCanvasReport("sheet_dog_closeup", sheet);
    }

    // 2b. Multi-angle turntable sheet (5 breeds x [Front 0, 3/4 -0.52, Side Profile +1.25, Rear-3/4 +2.35]) at 2.0x.
    {
        const int cw = 280, ch = 260;
        Canvas2D sheet(cw * 4, ch * kBreedCount);
        fillBackdrop(sheet, sheetBg);
        const float angs[4] = {0.0f, -0.52f, 1.25f, 2.35f};
        for (int r = 0; r < kBreedCount; ++r) {
            for (int c = 0; c < 4; ++c) {
                const float x0 = c * static_cast<float>(cw);
                const float y0 = r * static_cast<float>(ch);
                Path2D card;
                card.addRoundedRect({x0 + 6.0f, y0 + 6.0f, x0 + cw - 6.0f, y0 + ch - 6.0f}, 12.0f);
                sheet.fillPath(card, ColorF::fromHex(0xE1E5EC));
                DogSampleParams sp{};
                sp.state = DogState::Idle;
                sp.breed = breeds[r];
                sp.timeSec = 0.25f;
                sp.yawRad = angs[c];
                sp.origin = {x0 + cw * 0.50f, y0 + ch * 0.76f};
                sp.scale = 2.00f;
                dog.renderStateSample(sheet, sp);
            }
        }
        EXPECT(sheet.savePng("sheet_dog_angles.png"));
        printCanvasReport("sheet_dog_angles", sheet);
    }

    // 3. Lifecycle & interaction verification: Idle -> Sit -> Sleep -> Wait doesn't wake -> Wheel wakes -> Bark -> DragBall.
    constexpr double dt = 1.0 / 60.0;
    double t = 0.0;
    InputSnapshot snap{};
    snap.monitorRect = RectI{0, 0, 1920, 1080};
    snap.dpiScale = 1.0f;
    snap.cursorPos = {600.0f, 500.0f};
    for (int i = 0; i < 10; ++i) { t += dt; snap.time = t; dog.update(snap, dt); }
    for (int i = 0; i < 90; ++i) { t += dt; snap.time = t; dog.update(snap, dt); }
    for (int i = 0; i < 140; ++i) { t += dt; snap.time = t; dog.update(snap, dt); }
    EXPECT(dog.recommendedHz(120) <= 20.0);

    snap.semanticCursor = CursorSemantic::Wait;
    for (int i = 0; i < 20; ++i) { t += dt; snap.time = t; dog.update(snap, dt); }
    EXPECT(dog.recommendedHz(120) <= 20.0);

    snap.semanticCursor = CursorSemantic::Arrow;
    snap.wheelDeltaY = -120;
    t += dt; snap.time = t; dog.update(snap, dt);
    snap.wheelDeltaY = 0;
    for (int i = 0; i < 8; ++i) { t += dt; snap.time = t; dog.update(snap, dt); }
    EXPECT(dog.recommendedHz(120) >= 60.0);

    snap.dragging = true;
    for (int i = 0; i < 12; ++i) {
        snap.cursorPos.x += 12.0f;
        snap.delta = {12.0f, 0.0f};
        snap.speed = 720.0f;
        t += dt; snap.time = t;
        dog.update(snap, dt);
    }
    LayerRequest breq = dog.propLayerRequest();
    EXPECT(breq.visible && breq.width > 0 && breq.height > 0);
    Canvas2D ballCanvas(breq.width, breq.height);
    dog.renderProp(ballCanvas, 1.0f);
    EXPECT(ballCanvas.computeStats(24).opaqueCount > 200);

    snap.dragging = false;
    snap.delta = {};
    snap.speed = 0.0f;
    snap.leftClicked = true;
    t += dt; snap.time = t; dog.update(snap, dt);
    snap.leftClicked = false;
    for (int i = 0; i < 10; ++i) { t += dt; snap.time = t; dog.update(snap, dt); }
    LayerRequest creq = dog.characterLayerRequest();
    Canvas2D barkCanvas(creq.width, creq.height);
    dog.renderCharacter(barkCanvas, 1.0f);
    EXPECT(barkCanvas.computeStats(24).opaqueCount > 500);

    std::cout << "[PASS] testDogBreedsAndMotion\n";
}

void testDogGpuSdf3DAndParity() {
#ifdef _WIN32
    const auto tInit0 = std::chrono::steady_clock::now();
    auto gpuDev = gpu::createPlatformGpuDevice();
    const double d3d12InitMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tInit0).count();
    EXPECT(gpuDev != nullptr && gpuDev->isAvailable());
    if (!gpuDev || !gpuDev->isAvailable()) return;
    std::cout << "[PERF-INIT] d3d12_init_ms=" << std::fixed << std::setprecision(2) << d3d12InitMs << "\n";
    EXPECT(d3d12InitMs < 1500.0);

    ThemeRuntimeOptions opts{};
    opts.variantIndex = 0;
    opts.scale = 1.0f;
    DogTheme dog;
    EXPECT(dog.initialize(opts));
    dog.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {600.0f, 500.0f});

    const ColorF sheetBg = ColorF::fromHex(0xECEEF2);
    constexpr int kBreedCount = static_cast<int>(DogBreed::Count);
    const DogBreed breeds[kBreedCount] = {DogBreed::Samoyed, DogBreed::Shiba, DogBreed::Golden, DogBreed::Corgi, DogBreed::Husky};

    // 0. Measure lazy shader compile on first dog frame + steady-state GPU frame time.
    {
        DogSampleParams sp{};
        sp.state = DogState::Idle;
        sp.breed = DogBreed::Samoyed;
        sp.timeSec = 0.25f;
        sp.yawRad = -0.38f;
        sp.origin = {170.0f, 265.0f};
        sp.scale = 2.0f;
        gpu::GpuFrameScene firstScene;
        EXPECT(dog.buildStateSampleGpuScene(firstScene, sp, 340, 340));
        firstScene.widthPx = 340;
        firstScene.heightPx = 340;
        firstScene.globalAlpha = 255;
        Canvas2D firstOut;
        const auto tFirst0 = std::chrono::steady_clock::now();
        EXPECT(gpuDev->renderSceneToCanvasForTest(firstScene, firstOut));
        const double firstFrameMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tFirst0).count();
        double steadyGpuMs = 0.0;
        EXPECT(gpuDev->renderSceneToCanvasForTest(firstScene, firstOut, &steadyGpuMs));
        std::cout << "[PERF-INIT] dog_first_frame_ms=" << std::fixed << std::setprecision(2) << firstFrameMs
                  << " dog_steady_gpu_ms=" << std::setprecision(3) << steadyGpuMs << "\n";
        EXPECT(firstFrameMs < 1500.0);
        EXPECT(steadyGpuMs < 10.0);
    }

    // 0b. End-to-end live AppController GPU routing for all 5 dog breeds + D3D12 overlay present.
    {
        ControllerOptions cOpts{};
        cOpts.themeOverride = "dog";
        cOpts.variantOverride = 0;
        cOpts.pngDecoder = platform::decodePngBytes;
        cOpts.registerThemesFn = registerAllThemes;
        AppController ctrl;
        EXPECT(ctrl.init(cOpts));
        InputSnapshot snap{};
        snap.cursorPos = {600.0f, 500.0f};
        snap.monitorRect = RectI{0, 0, 1920, 1080};
        snap.dpiScale = 1.0f;
        snap.systemCursorVisible = true;
        snap.time = 0.1;

        for (int b = 0; b < kBreedCount; ++b) {
            EXPECT(ctrl.activateTheme("dog", b));
            ctrl.onMonitorChanged(snap.monitorRect, snap.dpiScale, snap.cursorPos);
            FrameOutput fo = ctrl.stepFrame(snap, 1.0 / 60.0, true);
            EXPECT(fo.charReq.visible);
            EXPECT(ctrl.hasCharGpuScene());
            EXPECT(ctrl.charGpuScene().hasDogSdf3D);
            Canvas2D liveOut;
            EXPECT(gpuDev->renderSceneToCanvasForTest(ctrl.charGpuScene(), liveOut));
            const size_t opq = liveOut.computeStats(24).opaqueCount;
            std::cout << "[LIVE-GPU-DOG] breed=" << b << " opaque=" << opq << "\n";
            EXPECT(opq > 1500);
        }

        // Verify DirectComposition overlay surface accepts dog GpuFrameScene.
        HINSTANCE inst = GetModuleHandleW(nullptr);
        const wchar_t* clsName = L"AnimatedCursor.TestDogOverlay";
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = testOverlayWndProc;
        wc.hInstance = inst;
        wc.lpszClassName = clsName;
        EXPECT(RegisterClassExW(&wc) != 0);
        auto surf = gpuDev->createOverlaySurface(inst, clsName, false);
        EXPECT(surf != nullptr);
        if (surf) {
            EXPECT(surf->presentScene(ctrl.charGpuScene(), 320, 280, true));
            surf.reset();
        }
        UnregisterClassW(clsName, inst);
    }

    // 1. CPU vs GPU parity check across all 5 breeds + airborne PounceAir & Bark (active-pixel MAD!).
    {
        struct ParityCase { const char* name; DogBreed breed; DogState state; float yaw; float scale; float timeSec; };
        const ParityCase pCases[] = {
            {"samoyed_idle", DogBreed::Samoyed, DogState::Idle,     -0.40f, 2.50f, 0.25f},
            {"shiba_idle",   DogBreed::Shiba,   DogState::Idle,     -0.38f, 2.00f, 0.25f},
            {"golden_happy", DogBreed::Golden,  DogState::HappyPet, -0.22f, 2.00f, 0.30f},
            {"corgi_pounce", DogBreed::Corgi,   DogState::PounceAir,-0.35f, 1.80f, 0.30f},
            {"husky_bark",   DogBreed::Husky,   DogState::Bark,     -0.32f, 1.80f, 0.30f}
        };
        for (const auto& pc : pCases) {
            const int tw = 340, th = 340;
            DogSampleParams sp{};
            sp.state = pc.state;
            sp.breed = pc.breed;
            sp.timeSec = pc.timeSec;
            sp.yawRad = pc.yaw;
            sp.origin = {tw * 0.50f, th * 0.78f};
            sp.scale = pc.scale;
            Canvas2D cpuOut(tw, th), gpuOut;
            dog.renderStateSample(cpuOut, sp);
            gpu::GpuFrameScene scene;
            EXPECT(dog.buildStateSampleGpuScene(scene, sp, tw, th));
            scene.widthPx = tw;
            scene.heightPx = th;
            scene.globalAlpha = 255;
            double gpuMs = 0.0;
            EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuOut, &gpuMs));
            EXPECT(gpuOut.width() == tw && gpuOut.height() == th);

            const size_t totalPx = static_cast<size_t>(tw) * th;
            const uint8_t* cp = cpuOut.data();
            const uint8_t* gp = gpuOut.data();
            size_t cpuOpaque = 0, gpuOpaque = 0, activePx = 0;
            double sumAbsActive = 0.0;
            for (size_t i = 0; i < totalPx; ++i) {
                const bool ca = (cp[i * 4 + 3] > 24);
                const bool ga = (gp[i * 4 + 3] > 24);
                if (ca) ++cpuOpaque;
                if (ga) ++gpuOpaque;
                EXPECT(gp[i * 4 + 0] <= gp[i * 4 + 3] &&
                       gp[i * 4 + 1] <= gp[i * 4 + 3] &&
                       gp[i * 4 + 2] <= gp[i * 4 + 3]);
                if (ca || ga) {
                    ++activePx;
                    for (int ch = 0; ch < 4; ++ch) {
                        sumAbsActive += std::abs(static_cast<int>(cp[i * 4 + ch]) - static_cast<int>(gp[i * 4 + ch]));
                    }
                }
            }
            const double ratio = static_cast<double>(gpuOpaque) / std::max<size_t>(1, cpuOpaque);
            const double activeMad = sumAbsActive / std::max<double>(1.0, static_cast<double>(activePx) * 4.0);
            std::cout << "[PERF-GPU-DOG] case=" << pc.name << " gpu_rb_ms=" << std::fixed << std::setprecision(3) << gpuMs
                      << " opaque_ratio=" << ratio << " active_mad=" << std::setprecision(2) << activeMad << "\n";
            EXPECT(ratio >= 0.97 && ratio <= 1.03);
            EXPECT(activeMad < 2.5);
        }
    }

    // 2. Verify GPU FX overlay ("WOOF!" / HappyPet hearts) composites cleanly and differs from Idle.
    {
        const int tw = 360, th = 360;
        DogSampleParams sp{};
        sp.breed = DogBreed::Samoyed;
        sp.timeSec = 0.30f;
        sp.yawRad = -0.32f;
        sp.origin = {tw * 0.50f, th * 0.76f};
        sp.scale = 2.0f;
        gpu::GpuFrameScene sIdle, sBark;
        sp.state = DogState::Idle;
        EXPECT(dog.buildStateSampleGpuScene(sIdle, sp, tw, th));
        sIdle.widthPx = tw; sIdle.heightPx = th; sIdle.globalAlpha = 255;
        sp.state = DogState::Bark;
        EXPECT(dog.buildStateSampleGpuScene(sBark, sp, tw, th));
        sBark.widthPx = tw; sBark.heightPx = th; sBark.globalAlpha = 255;
        Canvas2D cIdle, cBark;
        EXPECT(gpuDev->renderSceneToCanvasForTest(sIdle, cIdle));
        EXPECT(gpuDev->renderSceneToCanvasForTest(sBark, cBark));
        EXPECT(cIdle.pixelHash() != cBark.pixelHash());
    }

    // 3. 3.0x GPU close-up sheet (3x2): all 5 breeds Idle + Shiba Bark with "WOOF!" FX.
    {
        const int cw = 420, ch = 440;
        Canvas2D sheet(cw * 3, ch * 2);
        fillBackdrop(sheet, sheetBg);
        struct Case { int col, row; ColorF badge; DogBreed breed; DogState st; float yaw, yFrac; };
        const Case cases[6] = {
            {0, 0, ColorF::fromHex(0x4DA6F6), DogBreed::Samoyed, DogState::Idle,     -0.38f, 0.75f},
            {1, 0, ColorF::fromHex(0x2D8F5A), DogBreed::Shiba,   DogState::Idle,     -0.38f, 0.75f},
            {2, 0, ColorF::fromHex(0xD94B43), DogBreed::Golden,  DogState::Idle,     -0.38f, 0.75f},
            {0, 1, ColorF::fromHex(0xE85A78), DogBreed::Corgi,   DogState::Idle,     -0.38f, 0.77f},
            {1, 1, ColorF::fromHex(0x22A5D8), DogBreed::Husky,   DogState::Idle,     -0.38f, 0.75f},
            {2, 1, ColorF::fromHex(0xF0BE60), DogBreed::Golden,  DogState::HappyPet, -0.22f, 0.78f}
        };
        for (int i = 0; i < 6; ++i) {
            const auto& cs = cases[i];
            const float x0 = cs.col * static_cast<float>(cw);
            const float y0 = cs.row * static_cast<float>(ch);
            Path2D card;
            card.addRoundedRect({x0 + 8.0f, y0 + 8.0f, x0 + cw - 8.0f, y0 + ch - 8.0f}, 14.0f);
            sheet.fillPath(card, ColorF::fromHex(0xDDE2EB));
            drawCandidateBadgeLocal(sheet, {x0 + 22.0f, y0 + 22.0f}, static_cast<char>('1' + i), cs.badge);
            DogSampleParams sp{};
            sp.state = cs.st;
            sp.breed = cs.breed;
            sp.timeSec = 0.30f;
            sp.yawRad = cs.yaw;
            sp.origin = {cw * 0.50f, ch * cs.yFrac};
            sp.scale = (cs.st == DogState::HappyPet) ? 2.65f : 3.00f;
            gpu::GpuFrameScene scene;
            EXPECT(dog.buildStateSampleGpuScene(scene, sp, cw, ch));
            scene.widthPx = cw; scene.heightPx = ch; scene.globalAlpha = 255;
            Canvas2D cell;
            EXPECT(gpuDev->renderSceneToCanvasForTest(scene, cell));
            sheet.drawPbgra(cell.data(), cw, ch, RectF{x0, y0, x0 + cw, y0 + ch});
        }
        EXPECT(sheet.savePng("sheet_dog_gpu_closeup.png"));
        printCanvasReport("sheet_dog_gpu_closeup", sheet);
    }

    // 4. 2.2x GPU turntable sheet (5 breeds x [Front 0, 3/4 -0.52, Profile +1.25, Rear-3/4 +2.35]).
    {
        const int cw = 300, ch = 280;
        Canvas2D sheet(cw * 4, ch * kBreedCount);
        fillBackdrop(sheet, sheetBg);
        const float angs[4] = {0.0f, -0.52f, 1.25f, 2.35f};
        for (int r = 0; r < kBreedCount; ++r) {
            for (int c = 0; c < 4; ++c) {
                const float x0 = c * static_cast<float>(cw);
                const float y0 = r * static_cast<float>(ch);
                Path2D card;
                card.addRoundedRect({x0 + 6.0f, y0 + 6.0f, x0 + cw - 6.0f, y0 + ch - 6.0f}, 12.0f);
                sheet.fillPath(card, ColorF::fromHex(0xDDE2EB));
                DogSampleParams sp{};
                sp.state = DogState::Idle;
                sp.breed = breeds[r];
                sp.timeSec = 0.25f;
                sp.yawRad = angs[c];
                sp.origin = {cw * 0.50f, ch * 0.76f};
                sp.scale = 2.20f;
                gpu::GpuFrameScene scene;
                EXPECT(dog.buildStateSampleGpuScene(scene, sp, cw, ch));
                scene.widthPx = cw; scene.heightPx = ch; scene.globalAlpha = 255;
                Canvas2D cell;
                EXPECT(gpuDev->renderSceneToCanvasForTest(scene, cell));
                sheet.drawPbgra(cell.data(), cw, ch, RectF{x0, y0, x0 + cw, y0 + ch});
            }
        }
        EXPECT(sheet.savePng("sheet_dog_gpu_angles.png"));
        printCanvasReport("sheet_dog_gpu_angles", sheet);
    }
    std::cout << "[PASS] testDogGpuSdf3DAndParity\n";
#else
    std::cout << "[SKIP] testDogGpuSdf3DAndParity (non-Windows)\n";
#endif
}

void testHumanoidGpuMesh2DAndFacialRig() {
#ifdef _WIN32
    auto gpuDev = gpu::createPlatformGpuDevice();
    EXPECT(gpuDev != nullptr && gpuDev->isAvailable());
#endif
    const int cw = 188, ch = 204;
    Canvas2D sheet(cw * 5, ch);
    fillBackdrop(sheet, ColorF::fromHex(0xECEEF2));

    {
        ThemeRuntimeOptions opts{};
        opts.variantIndex = kLegacyDeepSeekStickerVariant;
        opts.scale = 1.0f;
        opts.bodyType = BodyType::Chibi;
        opts.pngDecoder = platform::decodePngBytes;
        AgentTheme theme(AgentKind::DeepSeek);
        EXPECT(theme.initialize(opts));
        theme.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});

        // 5 columns: idle open, gaze right, click happy, long quiet blink/drowsy, GPU D3D12 mesh render
        uint64_t hashes[4]{};
        for (int c = 0; c < 4; ++c) {
            int steps = (c == 0) ? 4 : (c == 1) ? 14 : (c == 2) ? 18 : 260;
            InputSnapshot snap{};
            snap.monitorRect = RectI{0, 0, 1920, 1080};
            snap.dpiScale = 1.0f;
            for (int i = 0; i < steps; ++i) {
                snap.time = (i + 1) / 60.0;
                snap.cursorPos = (c == 1) ? Vec2{760.0f, 440.0f} : Vec2{500.0f, 500.0f};
                snap.leftClicked = (c == 2 && i == 2);
                theme.update(snap, 1.0 / 60.0);
            }
            LayerRequest req = theme.characterLayerRequest();
            Canvas2D cpuC(req.width, req.height);
            theme.renderCharacter(cpuC, 1.0f);
            hashes[c] = cpuC.pixelHash();
            EXPECT(cpuC.computeStats(24).opaqueCount > 600);
            EXPECT(countEnclosedHeadHoles(cpuC.data(), req.width, req.height, 32) == 0);
            sheet.drawPbgra(cpuC.data(), req.width, req.height,
                            RectF{static_cast<float>(c * cw), 0.0f,
                                  static_cast<float>((c + 1) * cw), static_cast<float>(ch)});
        }
        EXPECT(hashes[0] != hashes[2]);

#ifdef _WIN32
        InputSnapshot snap{};
        snap.cursorPos = {660.0f, 470.0f};
        snap.monitorRect = RectI{0, 0, 1920, 1080};
        snap.dpiScale = 1.0f;
        snap.time = 0.20;
        theme.update(snap, 1.0 / 60.0);
        gpu::GpuFrameScene scene;
        EXPECT(theme.buildGpuScene(scene, 1.0f));
        EXPECT(!scene.meshes2D.empty());
        Canvas2D gpuOut;
        EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
        const uint8_t* gp = gpuOut.data();
        const size_t totalPx = static_cast<size_t>(gpuOut.width()) * gpuOut.height();
        for (size_t p = 0; p < totalPx; ++p) {
            EXPECT(gp[p * 4 + 0] <= gp[p * 4 + 3] &&
                   gp[p * 4 + 1] <= gp[p * 4 + 3] &&
                   gp[p * 4 + 2] <= gp[p * 4 + 3]);
        }
        EXPECT(gpuOut.computeStats(24).opaqueCount > 600);
        sheet.drawPbgra(gpuOut.data(), gpuOut.width(), gpuOut.height(),
                        RectF{static_cast<float>(4 * cw), 0.0f,
                              static_cast<float>(5 * cw), static_cast<float>(ch)});
#endif
    }
    EXPECT(sheet.savePng("sheet_humanoid_mesh2d_facial.png"));
    printCanvasReport("sheet_humanoid_mesh2d_facial", sheet);
    std::cout << "[PASS] testHumanoidGpuMesh2DAndFacialRig\n";
}

void testBlenderClipsAndMorphs() {
    auto path = std::filesystem::path(__FILE__).parent_path().parent_path() / "samples" / "Orbit.glb";
    if (!std::filesystem::exists(path)) path = "../samples/Orbit.glb";
    Model3DTheme theme(path, "orbit", "Orbit", ColorF::fromHex(0x57E5D8), true);
    ThemeRuntimeOptions opts{};
    opts.pngDecoder = platform::decodePngBytes;
    EXPECT(theme.initialize(opts));
    const auto& model = theme.model();
    EXPECT(theme.isLoaded() && model.hasSkin && model.animations.size() == 3);
    if (!theme.isLoaded() || model.animations.size() != 3) return;

    auto findClip = [&](std::string_view name) {
        size_t i = 0;
        while (i < model.animations.size() && model.animations[i].name != name) ++i;
        EXPECT(i < model.animations.size());
        return i;
    };
    const size_t idle = findClip("Idle"), run = findClip("Run"), click = findClip("Click");
    std::array<float, 64 * 16> matrices{};
    std::vector<float> weights;
    uint32_t bones = 0;
    auto sample = [&](size_t clip, float time, bool loop, const GlbBlendFrom* outgoing = nullptr) {
        EXPECT(sampleGlbAnimation(model, clip, time, loop, matrices, bones, &weights, outgoing));
        EXPECT(bones == 8 && !weights.empty());
    };
    sample(idle, 20.0f / 24, true);
    EXPECT(std::any_of(weights.begin(), weights.end(), [](float w) { return w > 0.99f; }));
    const GlbBlendFrom fromBlink{idle, 20.0f / 24, true, 0.25f};
    sample(run, 0.1f, true, &fromBlink);
    EXPECT(std::any_of(weights.begin(), weights.end(), [](float w) { return std::abs(w - 0.25f) < 0.001f; }));

    gpu::GpuFrameScene scene;
    const auto snapshot = [&](Model3DState state, float time) {
        return theme.buildSampleScene(scene, state, 0, time, 196, 1.0f, 1.0f) && scene.meshes3D.size() == 1;
    };
    EXPECT(snapshot(Model3DState::Idle, 20.0f / 24));
    if (scene.meshes3D.empty()) return;
    bool morphed = false, eye = false, metal = false, cloth = false;
    for (const auto& draw : scene.meshes3D.front().submeshes) {
        if (draw.morphedVertices) {
            EXPECT(draw.meshId == 0 && draw.verts == draw.morphedVertices.get());
            morphed = true;
        }
        if (draw.toonMaterial == gpu::ToonMaterial::Eye) {
            EXPECT(draw.outlineWidth == 0);
            eye = true;
        }
        if (draw.toonMaterial == gpu::ToonMaterial::Metal) metal = true;
        if (draw.toonMaterial == gpu::ToonMaterial::Cloth) cloth = true;
    }
    EXPECT(morphed && eye && metal && cloth);
    EXPECT(snapshot(Model3DState::Idle, 0.0f));
    for (const auto& draw : scene.meshes3D.front().submeshes) {
        EXPECT(draw.meshId != 0 && !draw.morphedVertices);
    }
    sample(run, 0.20f, true);
    EXPECT(snapshot(Model3DState::Walk, 0.20f)); // No Walk in this file, use Run.
    EXPECT(scene.meshes3D.front().boneMatrices == matrices);
    sample(click, 1.2f, false);
    EXPECT(snapshot(Model3DState::ClickWave, 1.2f));
    EXPECT(scene.meshes3D.front().boneMatrices == matrices);

    InputSnapshot input{};
    input.cursorPos = {500, 500};
    theme.onMonitorChanged(input.monitorRect, 1.0f, input.cursorPos);
    ChaseOutput chase{};
    chase.position = input.cursorPos;
    chase.atHome = true;
    chase.facingYaw3D = 0;
    theme.setExternalChaseOutput(chase);
#ifdef _WIN32
    auto dev = gpu::createPlatformGpuDevice();
    EXPECT(dev && dev->isAvailable());
#endif
    Canvas2D sheet(4 * 196, 196);
    fillBackdrop(sheet, ColorF::fromHex(0xEDF1FA));
    int column = 0;
    for (int frame = 0; frame < 110; ++frame) {
        input.time = (frame + 1) / 60.0;
        input.leftClicked = frame == 55;
        if (frame == 94) {
            chase.state = ChaseState::AccelerateRun;
            chase.atHome = false;
            theme.setExternalChaseOutput(chase);
        }
        theme.update(input, 1.0 / 60.0);
        if (frame != 1 && frame != 49 && frame != 67 && frame != 106) continue;
        EXPECT(theme.buildGpuScene(scene, 1.0f));
        if (frame == 67 || frame == 106) {
            sample(frame == 67 ? click : run, 0.20f, frame == 106);
            const auto& live = scene.meshes3D.front().boneMatrices;
            for (size_t i = 0; i < live.size(); ++i) EXPECT(std::abs(live[i] - matrices[i]) < 0.001f);
        }
        Canvas2D cpu(196, 196);
        theme.renderCharacter(cpu, 1.0f);
        EXPECT(cpu.computeStats(128).opaqueCount > 1800);
#ifdef _WIN32
        if (dev && dev->isAvailable()) {
            Canvas2D gpuOut;
            EXPECT(dev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
            const double error = computeMeanAbsDiff(cpu, gpuOut);
            std::cout << "[Orbit] frame=" << frame << " cpu_gpu_mad=" << error << "\n";
            EXPECT(error < 0.65);
        }
#endif
        const float x = column++ * 196.0f;
        sheet.drawPbgra(cpu.data(), 196, 196, {x, -27, x + 196, 169});
    }
    EXPECT(sheet.savePng("sheet_orbit_clips.png"));
    std::cout << "[PASS] testBlenderClipsAndMorphs\n";
}

void testToonFaceMaskAndScaling() {
    // Provide a tiny red-channel mask via the decoder callback. Test both light
    // directions and resizing through the supersampling threshold on one device.
    std::vector<uint8_t> bytes;
    EXPECT(buildProceduralTestGlb(bytes));
    auto read32 = [&](size_t i) {
        return uint32_t(bytes[i]) | uint32_t(bytes[i+1]) << 8 | uint32_t(bytes[i+2]) << 16 | uint32_t(bytes[i+3]) << 24;
    };
    auto write32 = [&](size_t i, uint32_t n) {
        for (int j = 0; j < 4; ++j) bytes[i + j] = static_cast<uint8_t>(n >> (j * 8));
    };
    const uint32_t len = read32(12);
    std::string json(bytes.begin() + 20, bytes.begin() + 20 + len);
    const auto material = json.find(R"("materials":[{)");
    EXPECT(material != std::string::npos);
    if (material == std::string::npos) return;
    json.replace(material, 14,
        R"("images":[{"bufferView":0,"mimeType":"image/png"}],"textures":[{"source":0}],)"
        R"("materials":[{"extras":{"faceSdfTexture":0},)");
    while (json.size() % 4 != 0) json.push_back(' ');
    bytes.erase(bytes.begin() + 20, bytes.begin() + 20 + len);
    bytes.insert(bytes.begin() + 20, json.begin(), json.end());
    write32(8, static_cast<uint32_t>(bytes.size()));
    write32(12, static_cast<uint32_t>(json.size()));
    const auto path = std::filesystem::temp_directory_path() / "ac_toon_mask.glb";
    {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }
    ThemeRuntimeOptions opts;
    opts.pngDecoder = [](const uint8_t*, size_t, int& w, int& h, std::vector<uint8_t>& px) {
        w = 2; h = 1;
        px = {0, 0, 0, 255, 0, 0, 255, 255};
        return true;
    };
    Model3DTheme theme(path);
    EXPECT(theme.initialize(opts));
    std::error_code ec;
    std::filesystem::remove(path, ec);
    EXPECT(theme.isLoaded());
    if (!theme.isLoaded()) return;
    gpu::GpuFrameScene scene;
    EXPECT(theme.buildSampleScene(scene, Model3DState::Idle, 0, 0, 196, 1, 1));
    const auto& face = scene.meshes3D.front().submeshes.front();
    EXPECT(face.toonMaterial == gpu::ToonMaterial::Skin && face.faceSdfTexId != 0);
    const bool initialSide = face.faceSdfMirrorU;
    EXPECT(theme.buildSampleScene(scene, Model3DState::Idle, kPi / 2, 0, 196, 1, 1));
    EXPECT(scene.meshes3D.front().submeshes.front().faceSdfMirrorU != initialSide);
#ifdef _WIN32
    auto dev = gpu::createPlatformGpuDevice();
    EXPECT(dev && dev->isAvailable());
    if (!dev || !dev->isAvailable()) return;
    theme.onMonitorChanged({0,0,1920,1080}, 1.0f, {360,300});
    for (float dpi : {1.0f, 1.75f, 2.0f, 1.0f}) {
        EXPECT(theme.buildGpuScene(scene, dpi));
        Canvas2D cpu(scene.widthPx, scene.heightPx), gpuOut;
        theme.renderCharacter(cpu, dpi);
        EXPECT(dev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
        EXPECT(computeMeanAbsDiff(cpu, gpuOut) < 0.65);
        const auto shaded = gpuOut.pixelHash();
        auto& sm = scene.meshes3D.front().submeshes.front();
        sm.faceSdfTexId = 0;
        sm.faceSdfPixels = nullptr;
        EXPECT(dev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
        EXPECT(shaded != gpuOut.pixelHash());
    }
#endif
    std::cout << "[PASS] testToonFaceMaskAndScaling\n";
}

void testGlbLoaderAndD3D12Mesh3DToon() {
    // 1. Procedural rigged GLB v2 sanity test
    std::vector<uint8_t> testGlbBytes;
    EXPECT(buildProceduralTestGlb(testGlbBytes));
    GlbModel procModel;
    std::string loadErr;
    EXPECT(loadGlbFromMemory(testGlbBytes.data(), testGlbBytes.size(), platform::decodePngBytes, procModel, &loadErr));
    EXPECT(!procModel.submeshes.empty() && procModel.bones.size() >= 2 && procModel.hasSkin);

    // 2. Drop-in ThemeRegistry discovery + HotReloadWatcher .glb/.vrm detection
    {
        auto tmpDir = std::filesystem::temp_directory_path() / "ac_glb_dropin_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        std::filesystem::create_directories(tmpDir / "models", ec);
        const auto modelFile = tmpDir / "models" / "test_custom.glb";
        {
            std::ofstream ofs(modelFile, std::ios::binary);
            ofs.write(reinterpret_cast<const char*>(testGlbBytes.data()), static_cast<std::streamsize>(testGlbBytes.size()));
        }
        ThemeRegistry reg;
        reg.setExternalModelLoader([](const std::filesystem::path& p, ThemeMetadata& outMeta) -> std::unique_ptr<ITheme> {
            if (!Model3DTheme::probeModelFile(p, outMeta)) return nullptr;
            return std::make_unique<Model3DTheme>(p, outMeta.id, outMeta.displayName, outMeta.accentColor);
        });
        reg.scanExternalDirectory(tmpDir);
        EXPECT(reg.findById("model3d_test_custom") != nullptr);

        HotReloadWatcher watcher;
        watcher.setAsyncMode(false);
        watcher.configure({}, {tmpDir});
        watcher.poll(0.0);
        {
            std::ofstream ofs(modelFile, std::ios::binary | std::ios::app);
            ofs.put('\0');
        }
        auto e1 = watcher.poll(1.0);
        auto e2 = watcher.poll(2.0);
        EXPECT(e1.themesChanged || e2.themesChanged);
        std::filesystem::remove_all(tmpDir, ec);
    }

    // 3. Verify reusable Model3DTheme + D3D12 Toon pipeline with procedural GLB (bundled broken models removed).
    std::filesystem::path tempFallback = std::filesystem::temp_directory_path() / "ac_proc_test.glb";
    {
        std::ofstream ofs(tempFallback, std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(testGlbBytes.data()), static_cast<std::streamsize>(testGlbBytes.size()));
    }
    Model3DTheme m3d(tempFallback, "proc_3d", "Procedural 3D");
    ThemeRuntimeOptions opts{};
    opts.scale = 1.0f;
    opts.pngDecoder = platform::decodePngBytes;
    EXPECT(m3d.initialize(opts));
    EXPECT(m3d.isLoaded());
    m3d.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
#ifdef _WIN32
    auto gpuDev = gpu::createPlatformGpuDevice();
    EXPECT(gpuDev != nullptr && gpuDev->isAvailable());
#endif
    // The live pose includes the head joint's gaze. Compare the same pose on both paths,
    // including the silhouette and internal occlusion edges of the two intersecting boxes.
    InputSnapshot input{};
    input.cursorPos = {500.0f, 500.0f};
    const auto layer = m3d.characterLayerRequest();
    uint64_t idleHash = 0;
    for (int frame = 0; frame <= 30; ++frame) {
        input.time = (frame + 1) / 60.0;
        input.delta = frame > 5 ? Vec2{14.0f, -2.0f} : Vec2{};
        input.cursorPos = input.cursorPos + input.delta;
        input.velocity = input.delta * 60.0f;
        input.speed = length2(input.velocity);
        m3d.update(input, 1.0 / 60.0);
        if (frame != 5 && frame != 30) continue;
        Canvas2D cpuC(layer.width, layer.height);
        m3d.renderCharacter(cpuC, 1.0f);
        EXPECT(cpuC.computeStats(128).opaqueCount > 500);
        if (frame == 5) idleHash = cpuC.pixelHash();
        else EXPECT(cpuC.pixelHash() != idleHash);
#ifdef _WIN32
        gpu::GpuFrameScene scene;
        EXPECT(m3d.buildGpuScene(scene, 1.0f));
        Canvas2D gpuC;
        EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuC, nullptr));
        EXPECT(computeMeanAbsDiff(cpuC, gpuC) < 0.5);
#endif
    }

#ifdef _WIN32
    const int cw = 196;
    uint64_t angleHashes[4]{};
    for (int i = 0; i < 4; ++i) {
        float yaw = static_cast<float>(i) * (kTau / 4.0f);
        gpu::GpuFrameScene scene;
        EXPECT(m3d.buildSampleScene(scene, Model3DState::Idle, yaw, 0.25f, cw, 1.0f, 1.0f));
        Canvas2D gpuOut;
        EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
        EXPECT(gpuOut.computeStats(24).opaqueCount > 500);
        const uint8_t* gp = gpuOut.data();
        const size_t totalPx = static_cast<size_t>(gpuOut.width()) * gpuOut.height();
        for (size_t p = 0; p < totalPx; ++p) {
            EXPECT(gp[p * 4 + 0] <= gp[p * 4 + 3] &&
                   gp[p * 4 + 1] <= gp[p * 4 + 3] &&
                   gp[p * 4 + 2] <= gp[p * 4 + 3]);
        }
        angleHashes[i] = gpuOut.pixelHash();
    }
    EXPECT(angleHashes[0] != angleHashes[1] || angleHashes[0] != angleHashes[2]);
#endif

    std::error_code ec;
    std::filesystem::remove(tempFallback, ec);
    std::cout << "[PASS] testGlbLoaderAndD3D12Mesh3DToon\n";
}

int main() {
    std::cout << "Running AnimatedCursor core_tests on platform=" << platform::platformKey() << "\n";
    testSprings();
    testCanvas2DVector();
    testSparseSpriteBounds();
    testGestureTracker();
    testSdfRig();
    testChasePhysics();
    testChaseSCurveAndLongDistance();
    testCrossMonitorChase();
    testChaseC1VelocityAndBoundedJerk();
    testChaseFrameRateInvarianceAndSpikeStability();
    testChaseZeroCrossingSmoothOrbit();
    testChaseNoOrbitAroundMouse();
    testChaseHysteresisNoFlicker();
    testChaseMixedDpiLShapedMonitors();
    testChaseSpeedCompletionTimeScaling();
    testDirectFollowModeNoDetach();
    testChaseTrackingResponsiveness();
    testChaseUpperLeftNoOscillationAndCorners();
    testEnglishTypingCursorVisibility();
    testDpiResponsiveSettingsAndCursor();
    testSystemCursorHideSync();
    testLoadingNoFalseWake();
    testCursorSprites();
    testHotReloadWatcher();
    testConfigStore();
    testMemoryHygieneAndLazyResources();
    testAniLoader();
    testThemesAndRender();
    testAgentRenderPerformance();
    testHumanoidStrideAndSubpixelPerf();
    testHumanoidVolumetric3DTurn();
    testGpuD3D12VolumetricRenderAndBenchmark();
    testGpuD3D12SettingsUiAndSwitching();
    testDeepSeekAnimatedFigure();
    testDeepSeekStaticFigure();
    testCosplayStationOutfitAndHeadwear();
    testNoHeadTransparentCutoutHoles();
    testScrollWheelSomersaultAndSpin();
    testBodyTypeProportionWarp();
    testDeepSeekLive2DAndComponentPhysics();
    testToothlessCatGradeMotion();
    testDogBreedsAndMotion();
    testDogGpuSdf3DAndParity();
    testHumanoidGpuMesh2DAndFacialRig();
    testGlbAnimationSampler();
    testToonFaceMaskAndScaling();
    testBlenderClipsAndMorphs();
    testGlbLoaderAndD3D12Mesh3DToon();
    testD3D12OverlayClickThrough();

    if (g_failures == 0) {
        std::cout << "\nALL TESTS PASSED\n";
        return 0;
    }
    std::cerr << "\n" << g_failures << " TEST(S) FAILED\n";
    return 1;
}
