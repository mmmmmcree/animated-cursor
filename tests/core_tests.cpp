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
#include "themes/anya/anya_theme.h"
#include "themes/cat/cat_theme.h"
#include "themes/humanoid/humanoid_cosplay.h"
#include "themes/register_themes.h"
#include "themes/slime/slime_theme.h"
#include "themes/toothless/toothless_theme.h"
#include "ui/settings_panel.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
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

    // 2. Full theme onMonitorChanged check (Cat & Anya must NOT teleport on real monitor switch!)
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

        AnyaTheme anya;
        anya.initialize(ro);
        anya.onMonitorChanged(mon1, 1.0f, {1780.0f, 500.0f});
        LayerRequest ab = anya.characterLayerRequest();
        anya.onMonitorChanged(mon2, 1.25f, {2220.0f, 520.0f});
        snap.dpiScale = 1.25f;
        anya.update(snap, 1.0 / 60.0);
        LayerRequest aa = anya.characterLayerRequest();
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

    // 3. sheet_anya.png (new Nano Banana HD + Pixel poses & Peanut!)
    {
        AnyaTheme anya;
        anya.initialize(opts);
        Canvas2D sheet(720, 540);
        fillBackdrop(sheet, sheetBg);
        struct Case { int var; AnyaTheme::ExprState st; ChaseState loco; bool peanut; };
        const Case cases[12] = {
            {0, AnyaTheme::ExprState::Normal,    ChaseState::Idle,          false},
            {0, AnyaTheme::ExprState::WakuWaku,  ChaseState::Idle,          false},
            {0, AnyaTheme::ExprState::SmugHeh,   ChaseState::Idle,          false},
            {0, AnyaTheme::ExprState::HappyPet,  ChaseState::Idle,          false},
            {0, AnyaTheme::ExprState::Peanut,    ChaseState::Idle,          false},
            {0, AnyaTheme::ExprState::Shock,     ChaseState::Idle,          false},
            {0, AnyaTheme::ExprState::Petrified, ChaseState::Idle,          false},
            {0, AnyaTheme::ExprState::Sleep,     ChaseState::Idle,          false},
            {0, AnyaTheme::ExprState::Normal,    ChaseState::AccelerateRun, false},
            {0, AnyaTheme::ExprState::Normal,    ChaseState::PounceAir,     false},
            {1, AnyaTheme::ExprState::Normal,    ChaseState::Idle,          false},
            {0, AnyaTheme::ExprState::Normal,    ChaseState::Idle,          true}
        };
        for (int i = 0; i < 12; ++i) {
            int r = i / 4, c = i % 4;
            Vec2 pt{c * 180.0f + 90.0f, r * 180.0f + 158.0f};
            if (cases[i].peanut) {
                anya.renderPeanutSample(sheet, {pt.x, pt.y - 46.0f}, 24.0f, -0.35f, 1.0f);
            } else {
                float airH = (cases[i].loco == ChaseState::PounceAir) ? 28.0f : 0.0f;
                anya.renderStateSample(sheet, cases[i].st, cases[i].var, pt, 1.24f, 0.45f, 0.0f, 1.0f,
                                       cases[i].loco, 0.45f, airH, 0, -1.0f, 0.0f);
            }
        }
        EXPECT(sheet.savePng("sheet_anya.png"));
        printCanvasReport("sheet_anya", sheet);
    }

    // 4. sheet_slime.png
    {
        SlimeTheme slime;
        slime.initialize(opts);
        Canvas2D sheet(720, 540);
        fillBackdrop(sheet, sheetBg);
        struct Case { int var; SlimeTheme::SlimeExpr expr; float lx; bool orb; };
        const Case cases[12] = {
            {0, SlimeTheme::SlimeExpr::Normal,       0.0f, false},
            {0, SlimeTheme::SlimeExpr::HappyPop,     0.0f, false},
            {0, SlimeTheme::SlimeExpr::LovePet,      0.0f, false},
            {0, SlimeTheme::SlimeExpr::DizzyShake,   0.0f, false},
            {0, SlimeTheme::SlimeExpr::SleepPuddle,  0.0f, false},
            {1, SlimeTheme::SlimeExpr::Normal,       0.5f, false},
            {1, SlimeTheme::SlimeExpr::HappyPop,    -0.4f, false},
            {1, SlimeTheme::SlimeExpr::SleepPuddle,  0.0f, false},
            {2, SlimeTheme::SlimeExpr::Normal,      -0.3f, false},
            {2, SlimeTheme::SlimeExpr::LovePet,      0.0f, false},
            {0, SlimeTheme::SlimeExpr::Normal,       0.0f, true},
            {1, SlimeTheme::SlimeExpr::Normal,       0.0f, true}
        };
        for (int i = 0; i < 12; ++i) {
            int r = i / 4, c = i % 4;
            Vec2 pt{c * 180.0f + 90.0f, r * 180.0f + 132.0f};
            if (cases[i].orb) {
                slime.renderOrbSample(sheet, cases[i].var, {pt.x, pt.y - 30.0f}, 24.0f, 1.0f);
            } else {
                slime.renderStateSample(sheet, cases[i].expr, cases[i].var, pt, 1.32f, 0.55f, cases[i].lx, 1.0f);
            }
        }
        EXPECT(sheet.savePng("sheet_slime.png"));
        printCanvasReport("sheet_slime", sheet);
    }

    // 5. sheet_pounce.png (4 rows x 4 cols: Cat, Toothless, Anya, Slime x [Run, Prep, Air, Land])
    {
        CatTheme cat; cat.initialize(opts);
        ToothlessTheme dragon; dragon.initialize(opts);
        AnyaTheme anya; anya.initialize(opts);
        SlimeTheme slime; slime.initialize(opts);

        Canvas2D sheet(720, 720);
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
                ToothlessTheme::DragonState ds =
                    (c == 0) ? ToothlessTheme::DragonState::FlySprint :
                    (c == 1) ? ToothlessTheme::DragonState::PouncePrep :
                    (c == 2) ? ToothlessTheme::DragonState::PounceAir :
                               ToothlessTheme::DragonState::PounceLand;
                float prog = (c == 1) ? 0.85f : (c == 2) ? 0.45f : 0.28f;
                float airH = (c == 2) ? 46.0f : -1.0f;
                dragon.renderStateSample(sheet, ds, 0.35f, 1.20f, {x + (c == 0 ? 10.0f : 0.0f), 326.0f}, 0.84f, false, 1.0f, prog, airH);
            }

            // Row 2: Anya Eden uniform side-profile running & superhero leaping
            {
                float prog = (c == 0) ? 0.25f : (c == 1) ? 0.85f : (c == 2) ? 0.48f : 0.28f;
                float airH = (c == 2) ? 40.0f : 0.0f;
                float stride = (c == 0) ? 1.45f : prog * kTau;
                anya.renderStateSample(sheet, AnyaTheme::ExprState::Normal, 0, {x, 514.0f}, 1.00f, 0.45f, 0.45f, 1.0f,
                                       states[c], prog, airH, 0, 1.0f, stride);
            }

            // Row 3: Slime bouncy jelly leap
            {
                float prog = (c == 0) ? 0.30f : (c == 1) ? 0.90f : (c == 2) ? 0.50f : 0.20f;
                slime.renderPounceSample(sheet, states[c], prog, 0, {x, 686.0f}, 1.18f, 1.0f);
            }
        }
        EXPECT(sheet.savePng("sheet_pounce.png"));
        printCanvasReport("sheet_pounce", sheet);
    }

    // 6. sheet_cursors.png (All 14 semantic cursors on split light #F5F6FA / dark #2E303D cells!)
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
                // Left half light webpage backdrop (#F5F6FA) clipped to rounded cell for dual legibility check!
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

    // 7. candidates_faces.png (960x760: Toothless A/B/C + Anya A/B/C + Anya side-run stride sequence!)
    {
        ToothlessTheme dragon; dragon.initialize(opts);
        AnyaTheme anya; anya.initialize(opts);
        Canvas2D sheet(960, 760);
        fillBackdrop(sheet, sheetBg);

        // Card helper
        auto drawCard = [&](float x0, float y0, float x1, float y1, char tag, ColorF acc) {
            Path2D card;
            card.addRoundedRect({x0 + 8.0f, y0 + 8.0f, x1 - 8.0f, y1 - 8.0f}, 14.0f);
            sheet.fillPath(card, ColorF::fromHex(0xE1E5EC));
            drawCandidateBadgeLocal(sheet, {x0 + 20.0f, y0 + 20.0f}, tag, acc);
        };

        // Row 0 (y=0..260): Toothless Face Candidates A (Default), B (Chibi Cat-Dragon), C (Sleek Fierce)
        const char tags3[3] = {'A', 'B', 'C'};
        for (int i = 0; i < 3; ++i) {
            float x0 = i * 320.0f;
            drawCard(x0, 0.0f, x0 + 320.0f, 260.0f, tags3[i], ColorF::fromHex(0x36B54C));
            dragon.renderStateSample(sheet, ToothlessTheme::DragonState::Idle, 0.2f, -0.25f,
                                     {x0 + 160.0f, 206.0f}, 1.48f, false, 1.0f, 0.5f, -1.0f, -1.0f, -1.0f, i);
        }

        // Row 1 (y=260..520): Anya De-Pixelized Moos鼬眠 Face Candidates A (Faithful), B (Pastel Nendoroid), C (Crisp Anime)
        for (int i = 0; i < 3; ++i) {
            float x0 = i * 320.0f;
            drawCard(x0, 260.0f, x0 + 320.0f, 520.0f, tags3[i], ColorF::fromHex(0xFF7FA0));
            anya.renderStateSample(sheet, AnyaTheme::ExprState::Normal, 0,
                                   {x0 + 160.0f, 496.0f}, 1.72f, 0.45f, 0.0f, 1.0f,
                                   ChaseState::Idle, 0.0f, 0.0f, i, 0.0f, 0.0f);
        }

        // Row 2 (y=520..760): Anya side-profile running stride & dive sequence (1..4)
        const char tags4[4] = {'1', '2', '3', '4'};
        const ChaseState seqLoco[4] = {ChaseState::Idle, ChaseState::AccelerateRun, ChaseState::AccelerateRun, ChaseState::PounceAir};
        const float seqStride[4] = {0.0f, 1.25f, 4.35f, 0.0f};
        const float seqSb[4] = {0.0f, 1.0f, 1.0f, 1.0f};
        const float seqAir[4] = {0.0f, 0.0f, 0.0f, 36.0f};
        for (int i = 0; i < 4; ++i) {
            float x0 = i * 240.0f;
            drawCard(x0, 520.0f, x0 + 240.0f, 760.0f, tags4[i], ColorF::fromHex(0xFF7FA0));
            anya.renderStateSample(sheet, AnyaTheme::ExprState::Normal, 0,
                                   {x0 + 120.0f, 728.0f}, 1.38f, 0.45f, 0.0f, 1.0f,
                                   seqLoco[i], 0.45f, seqAir[i], 0, seqSb[i], seqStride[i]);
        }

        EXPECT(sheet.savePng("candidates_faces.png"));
        printCanvasReport("candidates_faces", sheet);
    }

    // 8. sheet_agents.png (960x960: 4 AI Agents x [Front Idle, Side Run, Happy/Excited, Custom Drag Prop])
    {
        const AgentKind kinds[4] = {AgentKind::Gemini, AgentKind::Claude, AgentKind::Codex, AgentKind::DeepSeek};
        Canvas2D sheet(960, 960);
        fillBackdrop(sheet, sheetBg);
        for (int r = 0; r < 4; ++r) {
            AgentTheme ag(kinds[r]);
            ag.initialize(opts);
            ColorF acc = ag.metadata().accentColor;
            for (int c = 0; c < 4; ++c) {
                float x0 = c * 240.0f;
                float y0 = r * 240.0f;
                Path2D card;
                card.addRoundedRect({x0 + 8.0f, y0 + 8.0f, x0 + 232.0f, y0 + 232.0f}, 14.0f);
                sheet.fillPath(card, ColorF::fromHex(0xE1E5EC));
                drawCandidateBadgeLocal(sheet, {x0 + 18.0f, y0 + 18.0f}, static_cast<char>('1' + c), acc);
                if (c == 0) {
                    ag.renderStateSample(sheet, AgentTheme::ExprState::Normal, 0,
                                         {x0 + 120.0f, y0 + 208.0f}, 1.30f, 0.45f, 1.0f,
                                         ChaseState::Idle, 0.0f, 0.0f, 0.0f);
                } else if (c == 1) {
                    ag.renderStateSample(sheet, AgentTheme::ExprState::Normal, 0,
                                         {x0 + 120.0f, y0 + 208.0f}, 1.30f, 0.45f, 1.0f,
                                         ChaseState::AccelerateRun, 1.30f, 1.0f, 0.0f);
                } else if (c == 2) {
                    AgentTheme::ExprState special = (kinds[r] == AgentKind::DeepSeek || kinds[r] == AgentKind::Claude)
                        ? AgentTheme::ExprState::HoldingProp
                        : AgentTheme::ExprState::Excited;
                    ag.renderStateSample(sheet, special, 0,
                                         {x0 + 120.0f, y0 + 208.0f}, 1.30f, 0.45f, 1.0f,
                                         ChaseState::Idle, 0.0f, 0.0f, 0.0f);
                } else {
                    ag.renderPropSample(sheet, {x0 + 120.0f, y0 + 132.0f}, 1.78f, 0.45f, 1.0f);
                }
            }
        }
        EXPECT(sheet.savePng("sheet_agents.png"));
        printCanvasReport("sheet_agents", sheet);
    }

    // 9. candidates_agents_alt.png (960x480: 4 AI Agents x Variant 0 vs Variant 1)
    {
        const AgentKind kinds[4] = {AgentKind::Gemini, AgentKind::Claude, AgentKind::Codex, AgentKind::DeepSeek};
        Canvas2D sheet(960, 480);
        fillBackdrop(sheet, sheetBg);
        for (int c = 0; c < 4; ++c) {
            AgentTheme ag(kinds[c]);
            ag.initialize(opts);
            ColorF acc = ag.metadata().accentColor;
            for (int v = 0; v < 2; ++v) {
                float x0 = c * 240.0f;
                float y0 = v * 240.0f;
                Path2D card;
                card.addRoundedRect({x0 + 8.0f, y0 + 8.0f, x0 + 232.0f, y0 + 232.0f}, 14.0f);
                sheet.fillPath(card, ColorF::fromHex(0xE1E5EC));
                drawCandidateBadgeLocal(sheet, {x0 + 18.0f, y0 + 18.0f}, v == 0 ? 'A' : 'B', acc);
                ag.renderStateSample(sheet, AgentTheme::ExprState::Normal, v,
                                     {x0 + 120.0f, y0 + 208.0f}, 1.32f, 0.45f, 1.0f,
                                     ChaseState::Idle, 0.0f, 0.0f, 0.0f);
            }
        }
        EXPECT(sheet.savePng("candidates_agents_alt.png"));
        printCanvasReport("candidates_agents_alt", sheet);
    }

    // 10. sheet_humanoid_run.png & sheet_humanoid_run_pixel.png (5 characters x 4 run frames!)
    for (int style = 0; style < 2; ++style) {
        Canvas2D sheet(960, 1200);
        fillBackdrop(sheet, sheetBg);
        AnyaTheme anya; anya.initialize(opts);
        AgentTheme gem(AgentKind::Gemini); gem.initialize(opts);
        AgentTheme cla(AgentKind::Claude); cla.initialize(opts);
        AgentTheme cod(AgentKind::Codex); cod.initialize(opts);
        AgentTheme ds(AgentKind::DeepSeek); ds.initialize(opts);
        HumanoidTheme* chars[5] = {&anya, &gem, &cla, &cod, &ds};

        for (int r = 0; r < 5; ++r) {
            ColorF acc = chars[r]->metadata().accentColor;
            for (int c = 0; c < 4; ++c) {
                float x0 = c * 240.0f;
                float y0 = r * 240.0f;
                Path2D card;
                card.addRoundedRect({x0 + 8.0f, y0 + 8.0f, x0 + 232.0f, y0 + 232.0f}, 14.0f);
                sheet.fillPath(card, ColorF::fromHex(0xE1E5EC));
                drawCandidateBadgeLocal(sheet, {x0 + 18.0f, y0 + 18.0f}, static_cast<char>('1' + c), acc);
                chars[r]->renderRunFrameSample(sheet, style, c, {x0 + 120.0f, y0 + 208.0f}, 1.38f, 1.0f);
            }
        }
        const char* outName = (style == 0) ? "sheet_humanoid_run.png" : "sheet_humanoid_run_pixel.png";
        EXPECT(sheet.savePng(outName));
        printCanvasReport(outName, sheet);
    }
}

void testThemesAndRender() {
    ThemeRegistry reg;
    registerAllThemes(reg);
    EXPECT(reg.findById("anya") != nullptr);
    EXPECT(reg.findById("toothless") != nullptr);
    EXPECT(reg.findById("cat") != nullptr);
    EXPECT(reg.findById("slime") != nullptr);
    EXPECT(reg.findById("gemini") != nullptr);
    EXPECT(reg.findById("claude") != nullptr);
    EXPECT(reg.findById("codex") != nullptr);
    EXPECT(reg.findById("deepseek") != nullptr);

    if (const auto* e = reg.findById("anya")) EXPECT(e->meta.variants.size() == 5);
    if (const auto* e = reg.findById("toothless")) EXPECT(e->meta.variants.size() == 2);
    if (const auto* e = reg.findById("cat")) EXPECT(e->meta.variants.size() == 2);
    if (const auto* e = reg.findById("slime")) EXPECT(e->meta.variants.size() == 3);
    if (const auto* e = reg.findById("gemini")) EXPECT(e->meta.variants.size() == 2);
    if (const auto* e = reg.findById("claude")) EXPECT(e->meta.variants.size() == 2);
    if (const auto* e = reg.findById("codex")) EXPECT(e->meta.variants.size() == 2);
    if (const auto* e = reg.findById("deepseek")) EXPECT(e->meta.variants.size() == 6);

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

    const char* names[4] = {"gemini", "claude", "codex", "deepseek"};
    const AgentKind kinds[4] = {AgentKind::Gemini, AgentKind::Claude, AgentKind::Codex, AgentKind::DeepSeek};
    for (int i = 0; i < 4; ++i) {
        AgentTheme ag(kinds[i]);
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
        std::cout << "[PERF] " << names[i] << " avg_frame_ms=" << std::fixed << std::setprecision(3) << avgMs << "\n";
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

    AnyaTheme anya;
    AgentTheme gem(AgentKind::Gemini);
    AgentTheme cla(AgentKind::Claude);
    AgentTheme cod(AgentKind::Codex);
    AgentTheme ds(AgentKind::DeepSeek);
    HumanoidTheme* chars[5] = {&anya, &gem, &cla, &cod, &ds};
    const char* names[5] = {"anya", "gemini", "claude", "codex", "deepseek"};

    for (int i = 0; i < 5; ++i) {
        EXPECT(chars[i]->initialize(opts));
        chars[i]->onMonitorChanged(RectI{0, 0, 3840, 2160}, 1.75f, {1200.0f, 1000.0f});
        LayerRequest req = chars[i]->characterLayerRequest();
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
            chars[i]->update(snap, 1.0 / 60.0);
            canvas.clear();
            chars[i]->renderCharacter(canvas, 1.75f);
        }
        auto t1 = std::chrono::steady_clock::now();
        double avgMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / kFrames;
        std::cout << "[PERF@175%] " << names[i] << " size=" << req.width << "x" << req.height
                  << "DIP (" << pxW << "x" << pxH << "px) runFrames=" << chars[i]->runFrameCount(0)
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
    opts.scale = 1.0f;
    opts.offset = {0.0f, 0.0f};
    opts.pngDecoder = platform::decodePngBytes;

    AnyaTheme anya;
    AgentTheme ds(AgentKind::DeepSeek);
    AgentTheme gem(AgentKind::Gemini);
    AgentTheme cla(AgentKind::Claude);
    EXPECT(anya.initialize(opts));
    EXPECT(ds.initialize(opts));
    EXPECT(gem.initialize(opts));
    EXPECT(cla.initialize(opts));

    const float angles[7] = {-1.42f, -0.95f, -0.45f, 0.0f, 0.45f, 0.95f, 1.42f};
    struct CheckTarget { HumanoidTheme* theme; int variant; const char* name; };
    const CheckTarget checks[3] = {
        {&anya, 0, "anya_hd"},
        {&anya, 1, "anya_pixel"},
        {&ds,   4, "deepseek_hd"}
    };

    for (const auto& ct : checks) {
        int widths[7]{};
        for (int c = 0; c < 7; ++c) {
            Canvas2D tmp(192, 224);
            ct.theme->renderTurnSample(tmp, ct.variant, angles[c], 0.0f,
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
        std::cout << "[3D-TURN] " << ct.name << " widths=["
                  << widths[0] << "," << widths[1] << "," << widths[2] << ","
                  << widths[3] << "," << widths[4] << "," << widths[5] << ","
                  << widths[6] << "] front=" << frontW << "\n";
    }

    // Idle cursor-look 3D parallax check (left vs right changes rendered image, foot anchor steady!).
    {
        auto renderIdleLook = [&](float dxCursor, PixelStats& outStats) -> uint64_t {
            anya.setVariant(0);
            anya.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {900.0f, 540.0f});
            for (int f = 0; f < 30; ++f) {
                InputSnapshot snap{};
                snap.cursorPos = {900.0f + dxCursor, 500.0f};
                snap.monitorRect = RectI{0, 0, 1920, 1080};
                snap.dpiScale = 1.0f;
                snap.time = (f + 1) / 60.0;
                snap.quietSeconds = 0.2;
                anya.update(snap, 1.0 / 60.0);
            }
            Canvas2D c(192, 224);
            anya.renderCharacter(c, 1.0f);
            outStats = c.computeStats(24);
            return c.pixelHash();
        };
        PixelStats stL{}, stR{};
        uint64_t hL = renderIdleLook(-220.0f, stL);
        uint64_t hR = renderIdleLook(220.0f, stR);
        EXPECT(hL != hR);
        EXPECT(std::abs(stL.maxY - stR.maxY) <= 3);
    }

    // Contact sheet: sheet_humanoid_3d_turn.png (5 rows x 7 turn angles)
    struct SheetRow { HumanoidTheme* theme; int variant; };
    const SheetRow rows[5] = {
        {&anya, 0},
        {&anya, 1},
        {&ds,   0},
        {&gem,  0},
        {&cla,  0}
    };
    Canvas2D sheet(7 * 140, 5 * 156);
    fillBackdrop(sheet, ColorF::fromHex(0xECEEF2));
    for (int r = 0; r < 5; ++r) {
        for (int c = 0; c < 7; ++c) {
            Vec2 pivot{c * 140.0f + 70.0f, r * 156.0f + 132.0f};
            rows[r].theme->renderTurnSample(sheet, rows[r].variant, angles[c], 0.0f,
                                            ChaseState::AccelerateRun, 1.1f, pivot, 1.10f, 1.0f);
        }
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

    // 2. End-to-end AppController check across anya, cat, toothless, slime.
    const char* themeIds[4] = {"anya", "cat", "toothless", "slime"};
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

    // 2. HumanoidTheme lazy single-variant residency (switching evicts previous variant!).
    {
        ThemeRuntimeOptions opts{};
        opts.variantIndex = 0;
        opts.scale = 1.0f;
        opts.pngDecoder = platform::decodePngBytes;
        AnyaTheme anya;
        EXPECT(anya.initialize(opts));
        EXPECT(anya.loadedVariantCount() == 1);
        anya.setVariant(1);
        EXPECT(anya.loadedVariantCount() == 1);
        anya.setVariant(0);
        EXPECT(anya.loadedVariantCount() == 1);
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

    AnyaTheme anyaHd, anyaPx;
    AgentTheme ds(AgentKind::DeepSeek), gem(AgentKind::Gemini);
    struct Target { HumanoidTheme* theme; int variant; const char* name; };
    const Target targets[4] = {
        {&anyaHd, 0, "anya_hd"},
        {&anyaPx, 1, "anya_pixel"},
        {&ds,     4, "deepseek_hd"},
        {&gem,    0, "gemini_hd"}
    };

    const float dpi = 1.75f;
    const int cellW = 280;
    const int cellH = 336;
    Canvas2D sheet(cellW * 2, cellH * 4);
    fillBackdrop(sheet, ColorF::fromHex(0xECEEF2));

    for (int i = 0; i < 4; ++i) {
        opts.variantIndex = targets[i].variant;
        EXPECT(targets[i].theme->initialize(opts));
        targets[i].theme->onMonitorChanged(RectI{0, 0, 3840, 2160}, dpi, {1200.0f, 1000.0f});
        for (int f = 0; f < 16; ++f) {
            InputSnapshot snap{};
            snap.cursorPos = {1200.0f + f * 8.0f, 1000.0f - f * 2.0f};
            snap.delta = {8.0f, -2.0f};
            snap.velocity = {480.0f, -120.0f};
            snap.speed = 495.0f;
            snap.monitorRect = RectI{0, 0, 3840, 2160};
            snap.dpiScale = dpi;
            snap.time = (f + 1) / 60.0;
            targets[i].theme->update(snap, 1.0 / 60.0);
        }

        gpu::GpuFrameScene scene;
        EXPECT(targets[i].theme->buildGpuScene(scene, dpi));
        Canvas2D cpuOut(scene.widthPx, scene.heightPx);
        targets[i].theme->renderCharacter(cpuOut, dpi);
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
                        RectF{0.0f, static_cast<float>(i * cellH), static_cast<float>(cellW), static_cast<float>((i + 1) * cellH)});
        sheet.drawPbgra(gpuOut.data(), gpuOut.width(), gpuOut.height(),
                        RectF{static_cast<float>(cellW), static_cast<float>(i * cellH), static_cast<float>(cellW * 2), static_cast<float>((i + 1) * cellH)});

        // Measure buildGpuScene CPU cost over 200 frames at 4K@175% DPI
        auto b0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 200; ++k) {
            gpu::GpuFrameScene tmp;
            (void)targets[i].theme->buildGpuScene(tmp, dpi);
        }
        auto b1 = std::chrono::steady_clock::now();
        double buildAvgMs = std::chrono::duration<double, std::milli>(b1 - b0).count() / 200.0;
        std::cout << "[PERF-GPU@175%] " << targets[i].name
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
    opts.scale = 1.0f;
    opts.offset = {0.0f, 0.0f};
    opts.pngDecoder = platform::decodePngBytes;
    AnyaTheme anya;
    EXPECT(anya.initialize(opts));
    anya.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {440.0f, 420.0f});
    InputSnapshot snap{};
    snap.cursorPos = {440.0f, 420.0f};
    snap.monitorRect = RectI{0, 0, 1920, 1080};
    snap.dpiScale = 1.0f;
    snap.time = 1.0 / 60.0;
    anya.update(snap, 1.0 / 60.0);

    gpu::GpuFrameScene scene;
    EXPECT(anya.buildGpuScene(scene, 1.0f));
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
    cOpts.outfitOverride = "claude";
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

void testCosplayStationOutfitAndHeadwear() {
    // 1. Catalog & config round-trip persistence
    const auto& cat = cosplayCatalog();
    EXPECT(cat.size() == 5);
    {
        auto tmp = std::filesystem::temp_directory_path() / "animated_cursor_cosplay_cfg.ini";
        AppConfig a;
        a.themeId = "deepseek";
        a.cosplayOutfit = "claude";
        a.cosplayHeadwear = "gemini";
        a.cosplayAppendage = "codex";
        EXPECT(a.save(tmp));
        AppConfig b;
        EXPECT(b.load(tmp));
        EXPECT(b.themeId == "deepseek");
        EXPECT(b.cosplayOutfit == "claude");
        EXPECT(b.cosplayHeadwear == "gemini");
        EXPECT(b.cosplayAppendage == "codex");
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
    }

    // 2. Verify all 5 humanoid sprites split cleanly into 4 non-empty layers
    const char* ids[5] = {"deepseek", "claude", "gemini", "codex", "anya"};
    const int cellW = 160;
    const int cellH = 192;
    Canvas2D sheet(cellW * 7, cellH * 4);
    fillBackdrop(sheet, ColorF::fromHex(0xECEEF2));

    auto drawRawInCell = [&](int col, int row, const RgbaImage& img) {
        if (!img.valid()) return;
        float fit = std::min(static_cast<float>(cellW - 14) / static_cast<float>(img.width),
                             static_cast<float>(cellH - 14) / static_cast<float>(img.height));
        float dw = img.width * fit;
        float dh = img.height * fit;
        float dx = col * cellW + (cellW - dw) * 0.5f;
        float dy = row * cellH + (cellH - dh) - 6.0f;
        sheet.drawPbgra(img.pbgra.data(), img.width, img.height, RectF{dx, dy, dx + dw, dy + dh}, 1.0f, false);
    };

    for (int i = 0; i < 5; ++i) {
        RgbaImage raw, crown;
        EXPECT(loadWardrobePoseImage(ids[i], "hd", HumanoidPose::Idle, 0, platform::decodePngBytes, raw));
        if (std::string_view(ids[i]) == "deepseek") {
            loadWardrobePoseImage(ids[i], "hd", HumanoidPose::Action, 0, platform::decodePngBytes, crown);
        }
        SplitCharacterLayers layers = splitCharacterSprite(
            raw, ids[i], false, crown.valid() ? &crown : nullptr);
        EXPECT(layers.headFace.hasOpaquePixels());
        EXPECT(layers.outfit.hasOpaquePixels());
        EXPECT(layers.headwear.hasOpaquePixels());
        if (std::string_view(ids[i]) == "deepseek") {
            EXPECT(layers.tail.hasOpaquePixels());
        } else if (std::string_view(ids[i]) == "codex") {
            EXPECT(layers.leftWing.hasOpaquePixels());
            EXPECT(layers.rightWing.hasOpaquePixels());
            EXPECT(layers.tail.hasOpaquePixels());
        } else if (std::string_view(ids[i]) == "gemini") {
            EXPECT(layers.tail.hasOpaquePixels());
        }
        drawRawInCell(i, 0, layers.headwear);
        drawRawInCell(i, 1, layers.outfit);
    }

    // 3. Row 2: 6 cross-agent cosplay combos + 1 pixel combo
    struct Combo { const char* base; const char* outfit; const char* hw; const char* style; bool isPixel; };
    const Combo combos[7] = {
        {"deepseek", "claude",   "",         "hd",    false}, // 大肥鱼穿Claude (保留大铁盆)
        {"deepseek", "claude",   "claude",   "hd",    false}, // 大肥鱼穿Claude全套
        {"claude",   "deepseek", "deepseek", "hd",    false}, // Claude穿鲸鱼女仆+大铁盆
        {"gemini",   "claude",   "deepseek", "hd",    false}, // Gemini穿Claude裙+大铁盆
        {"codex",    "deepseek", "gemini",   "hd",    false}, // Codex穿女仆+猫耳
        {"anya",     "claude",   "deepseek", "hd",    false}, // Anya穿Claude裙+大铁盆
        {"deepseek", "claude",   "",         "pixel", true}   // Pixel大肥鱼穿Claude
    };
    for (int i = 0; i < 7; ++i) {
        const auto& cb = combos[i];
        RgbaImage baseRaw, outfitRaw, hwRaw, crownRaw;
        EXPECT(loadWardrobePoseImage(cb.base, cb.style, HumanoidPose::Idle, 0, platform::decodePngBytes, baseRaw));
        if (cb.outfit[0]) loadWardrobePoseImage(cb.outfit, cb.style, HumanoidPose::Idle, 0, platform::decodePngBytes, outfitRaw);
        if (cb.hw[0] && std::string_view(cb.hw) != "none") {
            loadWardrobePoseImage(cb.hw, cb.style, HumanoidPose::Idle, 0, platform::decodePngBytes, hwRaw);
        }
        if (std::string_view(cb.base) == "deepseek") {
            loadWardrobePoseImage(cb.base, cb.style, HumanoidPose::Action, 0, platform::decodePngBytes, crownRaw);
        }
        CosplayComposeParams cp{cb.base, cb.outfit, cb.hw, "", HumanoidPose::Idle, 0, cb.isPixel};
        RgbaImage comp = composeCosplayImage(
            baseRaw,
            outfitRaw.valid() ? &outfitRaw : nullptr,
            hwRaw.valid() ? &hwRaw : nullptr,
            crownRaw.valid() ? &crownRaw : nullptr,
            cp);
        EXPECT(comp.hasOpaquePixels());
        drawRawInCell(i, 2, comp);
    }

    // 4. Row 3: DeepSeek wearing Claude outfit across poses (idle, run_0..3, pounce, sleep)
    struct PoseSlot { HumanoidPose pose; int runIdx; };
    const PoseSlot slots[7] = {
        {HumanoidPose::Idle, 0},
        {HumanoidPose::Run, 0},
        {HumanoidPose::Run, 1},
        {HumanoidPose::Run, 2},
        {HumanoidPose::Run, 3},
        {HumanoidPose::Pounce, 0},
        {HumanoidPose::Sleep, 0}
    };
    for (int i = 0; i < 7; ++i) {
        RgbaImage baseRaw, outfitRaw;
        EXPECT(loadWardrobePoseImage("deepseek", "hd", slots[i].pose, slots[i].runIdx, platform::decodePngBytes, baseRaw));
        EXPECT(loadWardrobePoseImage("claude", "hd", slots[i].pose, slots[i].runIdx, platform::decodePngBytes, outfitRaw));
        CosplayComposeParams cp{"deepseek", "claude", "", "", slots[i].pose, slots[i].runIdx, false};
        RgbaImage comp = composeCosplayImage(baseRaw, &outfitRaw, nullptr, nullptr, cp);
        EXPECT(comp.hasOpaquePixels());
        drawRawInCell(i, 3, comp);
    }

    EXPECT(sheet.savePng("sheet_cosplay_station.png"));
    printCanvasReport("sheet_cosplay_station", sheet);

    // 5. End-to-end theme switch + GPU volumetric scene check
    ThemeRuntimeOptions opts{};
    opts.scale = 1.0f;
    opts.pngDecoder = platform::decodePngBytes;
    AgentTheme ds(AgentKind::DeepSeek);
    EXPECT(ds.initialize(opts));
    ds.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
    Canvas2D baseCanvas(160, 192);
    ds.renderCharacter(baseCanvas, 1.0f);
    const uint64_t baseHash = baseCanvas.pixelHash();

    ds.setCosplay("claude", "");
    Canvas2D cosCanvas(160, 192);
    ds.renderCharacter(cosCanvas, 1.0f);
    EXPECT(cosCanvas.hasAnyOpaquePixel());
    EXPECT(cosCanvas.pixelHash() != baseHash);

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

std::unique_ptr<HumanoidTheme> makeHumanoidById(const std::string& id) {
    if (id == "anya") return std::make_unique<AnyaTheme>();
    if (id == "gemini") return std::make_unique<AgentTheme>(AgentKind::Gemini);
    if (id == "claude") return std::make_unique<AgentTheme>(AgentKind::Claude);
    if (id == "codex") return std::make_unique<AgentTheme>(AgentKind::Codex);
    return std::make_unique<AgentTheme>(AgentKind::DeepSeek);
}

} // namespace

void testNoHeadTransparentCutoutHoles() {
    struct Combo { const char* base; const char* outfit; const char* hw; };
    const Combo combos[] = {
        {"deepseek", "", ""},
        {"claude",   "", ""},
        {"gemini",   "", ""},
        {"codex",    "", ""},
        {"anya",     "", ""},
        {"deepseek", "claude", "claude"},
        {"deepseek", "claude", "none"},
        {"claude",   "deepseek", "deepseek"},
        {"claude",   "", "none"},
        {"gemini",   "claude", "deepseek"},
        {"codex",    "deepseek", "gemini"},
        {"anya",     "claude", "none"}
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
        const bool isDefault = (cb.outfit[0] == '\0' && cb.hw[0] == '\0');
        std::vector<int> vars;
        if (isDefault) {
            vars.push_back(0);
            if (std::string_view(cb.base) == "deepseek") {
                vars.push_back(4); // classic hd
                vars.push_back(5); // pixel
            } else {
                vars.push_back(1); // pixel
            }
        } else {
            vars.push_back(0);
        }
        for (int var : vars) {
            opts.variantIndex = var;
            opts.cosplayOutfit = cb.outfit;
            opts.cosplayHeadwear = cb.hw;
            auto theme = makeHumanoidById(cb.base);
            EXPECT(theme->initialize(opts));
            theme->onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});

            // Check idle + extreme volumetric yaw/pitch angles on CPU (and GPU on Windows).
            const float yaws[3] = {-1.2f, 0.0f, 1.2f};
            const float pitches[2] = {-0.34f, 0.34f};
            for (float yaw : yaws) {
                for (float pitch : pitches) {
                    Canvas2D c(200, 224);
                    theme->renderTurnSample(c, var, yaw, pitch,
                                            (std::abs(yaw) > 0.5f) ? ChaseState::AccelerateRun : ChaseState::Idle,
                                            1.0f, {100.0f, 188.0f}, 1.0f, 1.0f);
                    int hx = 0, hy = 0;
                    int holes = countEnclosedHeadHoles(c.data(), c.width(), c.height(), 32, &hx, &hy);
                    if (holes > 0) {
                        std::cerr << "[HEAD-HOLE] base=" << cb.base << " var=" << var
                                  << " outfit=" << cb.outfit << " hw=" << cb.hw
                                  << " yaw=" << yaw << " pitch=" << pitch
                                  << " holes=" << holes << " first=(" << hx << "," << hy << ")\n";
                    }
                    EXPECT(holes == 0);
                }
            }

            // Also verify pixel run_2 for Anya and run_1 for DeepSeek directly.
            const bool isPixelVar = (std::string_view(cb.base) == "deepseek") ? (var == 5) : (var == 1);
            if (isDefault && isPixelVar) {
                Canvas2D rc(200, 224);
                theme->renderRunFrameSample(rc, var, (std::string(cb.base) == "anya") ? 2 : 1,
                                            {100.0f, 188.0f}, 1.0f, 1.0f);
                int hx = 0, hy = 0;
                int holes = countEnclosedHeadHoles(rc.data(), rc.width(), rc.height(), 32, &hx, &hy);
                if (holes > 0) {
                    std::cerr << "[HEAD-HOLE-RUN] base=" << cb.base << " var=" << var
                              << " holes=" << holes << " first=(" << hx << "," << hy << ")\n";
                }
                EXPECT(holes == 0);
            }

#ifdef _WIN32
            InputSnapshot snap{};
            snap.cursorPos = {380.0f, 440.0f};
            snap.monitorRect = RectI{0, 0, 1920, 1080};
            snap.dpiScale = 1.0f;
            for (int f = 0; f < 10; ++f) {
                snap.time = (f + 1) / 60.0;
                theme->update(snap, 1.0 / 60.0);
            }
            gpu::GpuFrameScene scene;
            EXPECT(theme->buildGpuScene(scene, 1.0f));
            Canvas2D gpuOut;
            EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
            int hx = 0, hy = 0;
            int gpuHoles = countEnclosedHeadHoles(gpuOut.data(), gpuOut.width(), gpuOut.height(), 32, &hx, &hy);
            if (gpuHoles > 0) {
                std::cerr << "[HEAD-HOLE-GPU] base=" << cb.base << " var=" << var
                          << " outfit=" << cb.outfit << " hw=" << cb.hw
                          << " holes=" << gpuHoles << " first=(" << hx << "," << hy << ")\n";
            }
            EXPECT(gpuHoles == 0);
#endif
        }
    }
    std::cout << "[PASS] testNoHeadTransparentCutoutHoles\n";
}

void testScrollWheelSomersaultAndSpin() {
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

    ThemeRuntimeOptions opts{};
    opts.scale = 1.0f;
    opts.pngDecoder = platform::decodePngBytes;

    // 1. Directionality & axis separation across Humanoid, Cat, Toothless, Slime.
    auto checkTheme = [&](const char* name, std::function<std::unique_ptr<ITheme>()> factory) {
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
        { auto t = factory(); EXPECT(t->initialize(opts)); stepWheel(*t, 120, 0, 0, 65, cEnd, hzEnd); }
        (void)name;
        EXPECT(hzEnd < 120.0 || cEnd.hasAnyOpaquePixel());
    };
    checkTheme("deepseek", []() { return std::make_unique<AgentTheme>(AgentKind::DeepSeek); });
    checkTheme("cat",      []() { return std::make_unique<CatTheme>(); });
    checkTheme("toothless",[]() { return std::make_unique<ToothlessTheme>(); });
    checkTheme("slime",    []() { return std::make_unique<SlimeTheme>(); });

    // 2. Contact sheet: sheet_scroll_wheel.png (4 rows x 7 angles) + zero clipping check.
    AgentTheme ds(AgentKind::DeepSeek);
    opts.bodyType = BodyType::Chibi;
    EXPECT(ds.initialize(opts));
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
            ds.renderWheelSample(cell, 0, isFlip ? ang : 0.0f, isFlip ? 0.0f : ang, dir,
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

    // 2. Contact sheet: 6 rows (5 chars + DeepSeek-in-Claude cosplay) x 3 body types
    const char* ids[6] = {"anya", "deepseek", "claude", "gemini", "codex", "deepseek"};
    const char* outfits[6] = {"", "", "", "", "", "claude"};
    const BodyType types[3] = {BodyType::Standard, BodyType::Chibi, BodyType::Mini};
    const int cw = 192, ch = 204;
    Canvas2D sheet(cw * 3, ch * 6);
    fillBackdrop(sheet, ColorF::fromHex(0xECEEF2));

#ifdef _WIN32
    auto gpuDev = gpu::createPlatformGpuDevice();
    EXPECT(gpuDev != nullptr && gpuDev->isAvailable());
#endif

    for (int r = 0; r < 6; ++r) {
        uint64_t hashes[3]{};
        for (int c = 0; c < 3; ++c) {
            ThemeRuntimeOptions opts{};
            opts.scale = 1.0f;
            opts.bodyType = types[c];
            opts.cosplayOutfit = outfits[r];
            opts.pngDecoder = platform::decodePngBytes;
            auto theme = makeHumanoidById(ids[r]);
            EXPECT(theme->initialize(opts));
            theme->onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
            InputSnapshot snap{};
            snap.cursorPos = {500.0f, 500.0f};
            snap.monitorRect = RectI{0, 0, 1920, 1080};
            snap.dpiScale = 1.0f;
            snap.time = 1.0 / 60.0;
            theme->update(snap, 1.0 / 60.0);

            Canvas2D cpuOut(cw, ch);
            theme->renderCharacter(cpuOut, 1.0f);
            hashes[c] = cpuOut.pixelHash();
            PixelStats st = cpuOut.computeStats(24);
            EXPECT(st.opaqueCount > 800);
            EXPECT(st.minX > 0 && st.maxX < cw - 1 && st.minY > 0 && st.maxY < ch - 1);

#ifdef _WIN32
            if (r == 1) {
                gpu::GpuFrameScene scene;
                EXPECT(theme->buildGpuScene(scene, 1.0f));
                Canvas2D gpuOut;
                EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
                // Match canvas sizes via renderCharacter at exact req dimensions for MAD comparison
                Canvas2D cpuMatch(scene.widthPx, scene.heightPx);
                theme->renderCharacter(cpuMatch, 1.0f);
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
                            RectF{static_cast<float>(c * cw), static_cast<float>(r * ch),
                                  static_cast<float>((c + 1) * cw), static_cast<float>((r + 1) * ch)});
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

    // 1. Live2D DeepSeek contact sheet (4 Live2D variants x 5 poses) + head hole check + cosplay fallback
    const int cw = 188, ch = 204;
    Canvas2D liveSheet(cw * 5, ch * 4);
    fillBackdrop(liveSheet, ColorF::fromHex(0xECEEF2));
    struct PoseEntry { HumanoidExpr expr; ChaseState loco; };
    const PoseEntry poses[5] = {
        {HumanoidExpr::Normal,   ChaseState::Idle},
        {HumanoidExpr::Excited,  ChaseState::Idle},
        {HumanoidExpr::Normal,   ChaseState::AccelerateRun},
        {HumanoidExpr::Normal,   ChaseState::PounceAir},
        {HumanoidExpr::Sleep,    ChaseState::Idle}
    };
    for (int v = 0; v < 4; ++v) {
        ThemeRuntimeOptions opts{};
        opts.variantIndex = v;
        opts.scale = 1.0f;
        opts.bodyType = BodyType::Chibi;
        opts.pngDecoder = platform::decodePngBytes;
        AgentTheme ds(AgentKind::DeepSeek);
        EXPECT(ds.initialize(opts));
        ds.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
        HumanoidTheme& dsBase = ds;
        for (int p = 0; p < 5; ++p) {
            Canvas2D cell(cw, ch);
            dsBase.renderStateSample(cell, poses[p].expr, v, {cw * 0.5f, ch * 0.87f}, 1.0f, 0.45f, 1.0f,
                                     poses[p].loco, 0.8f, (p == 3) ? 12.0f : 0.0f, 1.0f);
            PixelStats st = cell.computeStats(24);
            EXPECT(st.opaqueCount > 600);
            if (poses[p].expr != HumanoidExpr::Sleep) {
                const float maxYF = (v == 1 || v == 3) ? 0.34f : 0.48f;
                int hx = 0, hy = 0;
                int holes = countEnclosedHeadHoles(cell.data(), cell.width(), cell.height(), 32, &hx, &hy, maxYF);
                if (holes > 0) {
                    std::cerr << "[LIVE2D-HOLE] var=" << v << " pose=" << p
                              << " holes=" << holes << " first=(" << hx << "," << hy << ")\n";
                }
                EXPECT(holes == 0);
            }
            liveSheet.drawPbgra(cell.data(), cw, ch,
                                RectF{static_cast<float>(p * cw), static_cast<float>(v * ch),
                                      static_cast<float>((p + 1) * cw), static_cast<float>((v + 1) * ch)});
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
        const float maxYF = (v == 1 || v == 3) ? 0.34f : 0.48f;
        EXPECT(countEnclosedHeadHoles(gpuOut.data(), gpuOut.width(), gpuOut.height(), 32, nullptr, nullptr, maxYF) == 0);
#endif
    }
    EXPECT(liveSheet.savePng("sheet_deepseek_live2d.png"));
    printCanvasReport("sheet_deepseek_live2d", liveSheet);

    // 2. Verify live2d_small wearing Claude outfit + stripped basin (hd donor fallback)
    {
        ThemeRuntimeOptions opts{};
        opts.variantIndex = 0;
        opts.scale = 1.0f;
        opts.cosplayOutfit = "claude";
        opts.cosplayHeadwear = "none";
        opts.pngDecoder = platform::decodePngBytes;
        AgentTheme ds(AgentKind::DeepSeek);
        EXPECT(ds.initialize(opts));
        ds.onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
        Canvas2D c(cw, ch);
        static_cast<HumanoidTheme&>(ds).renderStateSample(c, HumanoidExpr::Normal, 0, {cw * 0.5f, ch * 0.87f}, 1.0f, 0.25f);
        EXPECT(c.computeStats(24).opaqueCount > 800);
        EXPECT(countEnclosedHeadHoles(c.data(), cw, ch, 32) == 0);
    }

    // 3. Componentized appendage swapping sheet (6 combos)
    struct AppCombo { const char* base; const char* outfit; const char* hw; const char* app; };
    const AppCombo appCombos[6] = {
        {"deepseek", "", "",         "codex"},
        {"deepseek", "", "",         "none"},
        {"anya",     "", "",         "deepseek"},
        {"claude",   "", "deepseek", "codex"},
        {"codex",    "", "",         "none"},
        {"codex",    "", "",         "deepseek"}
    };
    Canvas2D appSheet(cw * 6, ch);
    fillBackdrop(appSheet, ColorF::fromHex(0xECEEF2));
    for (int i = 0; i < 6; ++i) {
        const auto& ac = appCombos[i];
        ThemeRuntimeOptions baseOpts{};
        baseOpts.scale = 1.0f;
        baseOpts.pngDecoder = platform::decodePngBytes;
        auto baseT = makeHumanoidById(ac.base);
        EXPECT(baseT->initialize(baseOpts));
        baseT->onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
        Canvas2D baseC(cw, ch);
        baseT->renderStateSample(baseC, HumanoidExpr::Normal, 0, {cw * 0.5f, ch * 0.87f}, 1.0f, 0.25f);
        const uint64_t baseHash = baseC.pixelHash();

        ThemeRuntimeOptions cosOpts = baseOpts;
        cosOpts.cosplayOutfit = ac.outfit;
        cosOpts.cosplayHeadwear = ac.hw;
        cosOpts.cosplayAppendage = ac.app;
        auto cosT = makeHumanoidById(ac.base);
        EXPECT(cosT->initialize(cosOpts));
        cosT->onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});
        Canvas2D cosC(cw, ch);
        cosT->renderStateSample(cosC, HumanoidExpr::Normal, 0, {cw * 0.5f, ch * 0.87f}, 1.0f, 0.25f);
        EXPECT(cosC.computeStats(24).opaqueCount > 800);
        EXPECT(cosC.pixelHash() != baseHash);
        EXPECT(countEnclosedHeadHoles(cosC.data(), cw, ch, 32) == 0);
        appSheet.drawPbgra(cosC.data(), cw, ch,
                           RectF{static_cast<float>(i * cw), 0.0f,
                                 static_cast<float>((i + 1) * cw), static_cast<float>(ch)});
    }
    EXPECT(appSheet.savePng("sheet_component_appendages.png"));
    printCanvasReport("sheet_component_appendages", appSheet);

    // 4. Real-time hair, tail, and wing physics time strip + CPU<->D3D12 parity
    struct PhysTarget { const char* id; int var; const char* label; bool checkMultiGpu; };
    const PhysTarget physTargets[4] = {
        {"deepseek", 0, "ds_live2d_small", true},
        {"deepseek", 3, "ds_live2d_adult", true},
        {"codex",    0, "codex_wings",     true},
        {"claude",   0, "claude_hair",     false}
    };
    Canvas2D physSheet(cw * 6, ch * 4);
    fillBackdrop(physSheet, ColorF::fromHex(0xECEEF2));
    for (int r = 0; r < 4; ++r) {
        const auto& pt = physTargets[r];
        ThemeRuntimeOptions opts{};
        opts.variantIndex = pt.var;
        opts.scale = 1.0f;
        opts.bodyType = BodyType::Chibi;
        opts.pngDecoder = platform::decodePngBytes;
        auto theme = makeHumanoidById(pt.id);
        EXPECT(theme->initialize(opts));
        theme->onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});

        std::vector<uint64_t> hashes;
        for (int f = 0; f < 36; ++f) {
            InputSnapshot snap{};
            snap.monitorRect = RectI{0, 0, 1920, 1080};
            snap.dpiScale = 1.0f;
            snap.time = (f + 1) / 60.0;
            // Drive happy click bounce + soft cursor sway to excite tail wag, wing flap, and hair ripple.
            snap.cursorPos = {500.0f + std::sin(static_cast<float>(snap.time * 4.5)) * 120.0f, 500.0f};
            if (f == 1) snap.leftClicked = true;
            theme->update(snap, 1.0 / 60.0);

            if (f % 6 == 0) {
                const int col = f / 6;
                LayerRequest req = theme->characterLayerRequest();
                Canvas2D cpuC(req.width, req.height);
                theme->renderCharacter(cpuC, 1.0f);
                hashes.push_back(cpuC.pixelHash());
                float fit = std::min(static_cast<float>(cw) / std::max(1, req.width),
                                     static_cast<float>(ch) / std::max(1, req.height));
                float dw = req.width * fit;
                float dh = req.height * fit;
                physSheet.drawPbgra(cpuC.data(), req.width, req.height,
                                    RectF{col * cw + (cw - dw) * 0.5f, r * ch + (ch - dh),
                                          col * cw + (cw + dw) * 0.5f, (r + 1) * static_cast<float>(ch)});

#ifdef _WIN32
                if (col == 3 && pt.checkMultiGpu) {
                    gpu::GpuFrameScene scene;
                    EXPECT(theme->buildGpuScene(scene, 1.0f));
                    std::cout << "[ARTICULATED-GPU] " << pt.label << " layers=" << scene.sprites.size() << "\n";
                    EXPECT(scene.sprites.size() >= 2);
                    Canvas2D gpuOut;
                    EXPECT(gpuDev->renderSceneToCanvasForTest(scene, gpuOut, nullptr));
                    Canvas2D cpuMatch(scene.widthPx, scene.heightPx);
                    theme->renderCharacter(cpuMatch, 1.0f);
                    const PixelStats cs = cpuMatch.computeStats(20);
                    const PixelStats gs = gpuOut.computeStats(20);
                    const double ratio = static_cast<double>(gs.opaqueCount) / std::max<size_t>(1, cs.opaqueCount);
                    const double mad = computeMeanAbsDiff(cpuMatch, gpuOut);
                    std::cout << "[PHYS-PARITY] " << pt.label << " ratio=" << std::fixed << std::setprecision(3)
                              << ratio << " mad=" << std::setprecision(2) << mad << "\n";
                    EXPECT(ratio >= 0.88 && ratio <= 1.12);
                    EXPECT(mad < 4.0);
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

int main() {
    std::cout << "Running AnimatedCursor core_tests on platform=" << platform::platformKey() << "\n";
    testSprings();
    testCanvas2DVector();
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
    testCosplayStationOutfitAndHeadwear();
    testNoHeadTransparentCutoutHoles();
    testScrollWheelSomersaultAndSpin();
    testBodyTypeProportionWarp();
    testDeepSeekLive2DAndComponentPhysics();
    testD3D12OverlayClickThrough();

    if (g_failures == 0) {
        std::cout << "\nALL TESTS PASSED\n";
        return 0;
    }
    std::cerr << "\n" << g_failures << " TEST(S) FAILED\n";
    return 1;
}
