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

    ControllerOptions cOpts{};
    cOpts.pngDecoder = platform::decodePngBytes;
    cOpts.registerThemesFn = registerAllThemes;
    AppController ctrl;
    EXPECT(ctrl.init(cOpts));
    ctrl.setNativeCursorBaselinePx(48);
    EXPECT(std::abs(ctrl.effectiveThemeScale() - (48.0f * 0.92f / 84.0f)) < 0.02f);
    ctrl.setScale(2.0f);
    EXPECT(std::abs(ctrl.effectiveThemeScale() - (2.0f * 48.0f * 0.92f / 84.0f)) < 0.03f);
    ctrl.setPointerScale(1.5f);
    EXPECT(std::abs(ctrl.config().pointerScale - 1.5f) < 0.01f);
    ctrl.resetDefaults();
    EXPECT(std::abs(ctrl.config().pointerScale - 1.0f) < 0.01f);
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
        EXPECT(avg1x < 3.5);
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
        EXPECT(avg15x < 7.0);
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
    if (const auto* e = reg.findById("deepseek")) EXPECT(e->meta.variants.size() == 2);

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
        EXPECT(avgMs < 2.0);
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
        {&ds,   0, "deepseek_hd"}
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
            EXPECT(length2(o.position - o.desiredTarget) < 0.5f);
            EXPECT(o.state != ChaseState::PounceAir);
            EXPECT(o.airHeight == 0.0f);
            if (o.state == ChaseState::AccelerateRun) sawRun = true;
            if (i == 180) {
                EXPECT(o.state == ChaseState::Idle && o.settled);
            }
        }
        EXPECT(sawRun);
        EXPECT(cc.lastOutput().stridePhase > startStride + 0.5f);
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
    std::cout << "[GPU] backend=" << gpuDev->backendName() << "\n";
    EXPECT(gpuDev->backendName() == "D3D12");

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
        {&ds,     0, "deepseek_hd"},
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

        Canvas2D cpuOut(cellW, cellH);
        targets[i].theme->renderCharacter(cpuOut, dpi);

        gpu::GpuFrameScene scene;
        EXPECT(targets[i].theme->buildGpuScene(scene, dpi));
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
    testD3D12OverlayClickThrough();

    if (g_failures == 0) {
        std::cout << "\nALL TESTS PASSED\n";
        return 0;
    }
    std::cerr << "\n" << g_failures << " TEST(S) FAILED\n";
    return 1;
}
