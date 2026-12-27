#include "core/ani_loader.h"
#include "core/canvas2d.h"
#include "core/config_store.h"
#include "core/math_utils.h"
#include "core/theme_registry.h"
#include "core/types.h"
#include "platform/platform.h"
#include "themes/register_themes.h"
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>

using namespace ac;

namespace {

int g_failures = 0;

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

void testConfigStore() {
    auto tmp = std::filesystem::temp_directory_path() / "animated_cursor_test_cfg.ini";
    AppConfig a;
    a.themeId = "cat";
    a.variantIndex = 1;
    a.sizeScale = 1.35f;
    a.pointerMode = PointerMode::MiniArrow;
    a.targetFps = 120;
    a.stripCornerBadge = false;
    EXPECT(a.save(tmp));

    AppConfig b;
    EXPECT(b.load(tmp));
    EXPECT(b.themeId == "cat");
    EXPECT(b.variantIndex == 1);
    EXPECT(std::abs(b.sizeScale - 1.35f) < 0.01f);
    EXPECT(b.pointerMode == PointerMode::MiniArrow);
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
        std::cout << "[SKIP] Anya asset directory not present on this machine: " << pathToUtf8(root) << "\n";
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
              << " bbox=(" << st.minX << "," << st.minY << "," << st.maxX << "," << st.maxY << ")"
              << " avgRGBA=(" << st.avgR << "," << st.avgG << "," << st.avgB << "," << st.avgA << ")"
              << " fnv1a=0x" << std::hex << std::setw(16) << std::setfill('0') << c.pixelHash()
              << std::dec << std::setfill(' ') << "\n";
}

void testThemesAndRender() {
    ThemeRegistry reg;
    registerAllThemes(reg);
    EXPECT(reg.findById("anya") != nullptr);
    EXPECT(reg.findById("cat") != nullptr);
    EXPECT(reg.findById("slime") != nullptr);

    if (const auto* e = reg.findById("anya")) EXPECT(e->meta.variants.size() == 3);
    if (const auto* e = reg.findById("cat")) EXPECT(e->meta.variants.size() == 2);
    if (const auto* e = reg.findById("slime")) EXPECT(e->meta.variants.size() == 3);

    Canvas2D cChar, cProp;
    auto renderSnap = [&](const char* label, const char* themeId, int variant, bool triggerClick, bool dragging,
                          const char* charPng, const char* propPng) {
        std::filesystem::path packDir;
        auto theme = reg.createTheme(themeId, &packDir);
        EXPECT(theme != nullptr);
        if (!theme) return;

        ThemeRuntimeOptions rOpts{};
        rOpts.variantIndex = variant;
        rOpts.scale = 1.0f;
        rOpts.stripCornerBadge = true;
        rOpts.packDir = packDir;
        rOpts.pngDecoder = platform::decodePngBytes;
        EXPECT(theme->initialize(rOpts));
        theme->onMonitorChanged(RectI{0, 0, 1920, 1080}, 1.0f, {500.0f, 500.0f});

        double t = 0.0;
        for (int i = 0; i < 18; ++i) {
            t += 1.0 / 60.0;
            InputSnapshot snap{};
            snap.cursorPos = {500.0f + i * 10.0f, 500.0f};
            snap.delta = {10.0f, 0.0f};
            snap.velocity = {600.0f, 0.0f};
            snap.speed = 600.0f;
            snap.dpiScale = 1.0f;
            snap.time = t;
            snap.dragging = dragging;
            snap.leftClicked = (triggerClick && i == 10);
            snap.clickCombo = 2;
            theme->update(snap, 1.0 / 60.0);
        }

        auto creq = theme->characterLayerRequest();
        EXPECT(creq.visible && creq.width > 0 && creq.height > 0);
        cChar.resize(creq.width, creq.height);
        theme->renderCharacter(cChar, 1.0f);
        EXPECT(cChar.hasAnyOpaquePixel());
        EXPECT(cChar.savePng(charPng));
        printCanvasReport(label, cChar);

        if (propPng) {
            auto preq = theme->propLayerRequest();
            EXPECT(preq.visible && preq.width > 0 && preq.height > 0);
            cProp.resize(preq.width, preq.height);
            theme->renderProp(cProp, 1.0f);
            EXPECT(cProp.hasAnyOpaquePixel());
            EXPECT(cProp.savePng(propPng));
            std::string pLabel = std::string(label) + "_prop";
            printCanvasReport(pLabel.c_str(), cProp);
        }
    };

    renderSnap("anya_happy", "anya", 0, true, false, "test_anya_happy.png", nullptr);
    renderSnap("anya_peanut", "anya", 1, false, true, "test_anya_peanut.png", "test_anya_prop.png");
    renderSnap("cat", "cat", 0, true, true, "test_cat.png", "test_cat_yarn.png");
    renderSnap("slime", "slime", 0, true, true, "test_slime.png", "test_slime_orb.png");

    // Verify themed icon PNG export too.
    auto iconPx = Canvas2D::renderIconPixels(128, ColorF::fromHex(0xFF8FAB));
    EXPECT(Canvas2D::writePngFromPbgra("test_icon_128.png", 128, 128, iconPx.data()));
    std::cout << "[PASS] testThemesAndRender\n";
}

} // namespace

int main() {
    std::cout << "Running AnimatedCursor core_tests on platform=" << platform::platformKey() << "\n";
    testSprings();
    testConfigStore();
    testAniLoader();
    testThemesAndRender();

    if (g_failures == 0) {
        std::cout << "\nALL TESTS PASSED\n";
        return 0;
    }
    std::cerr << "\n" << g_failures << " TEST(S) FAILED\n";
    return 1;
}
