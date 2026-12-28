#pragma once

#include "canvas2d.h"
#include "math_utils.h"
#include "types.h"
#include <array>

namespace ac {

enum class ParticleType {
    Sparkle4,
    Heart,
    SweatDrop,
    ShockLine,
    SleepZ,
    MiniPeanut,
    Droplet,
    ClickRing,
    SpeedLine,
    TelepathyWave,
    MusicNote,
    PlasmaSpark,
    SmokePuff,
    PeanutCrumb
};

struct Particle {
    bool active = false;
    ParticleType type = ParticleType::Sparkle4;
    Vec2 pos{};
    Vec2 vel{};
    float gravity = 0.0f;
    float drag = 0.0f;
    float size = 8.0f;
    float rotation = 0.0f;
    float rotVel = 0.0f;
    float age = 0.0f;
    float lifetime = 0.6f;
    ColorF color{};
};

class ParticleSystem {
public:
    static constexpr size_t kMaxParticles = 96;

    void clear();
    void update(double dt);
    void render(Canvas2D& canvas) const;
    bool hasAlive() const { return aliveCount_ > 0; }
    const std::array<Particle, kMaxParticles>& particles() const { return pool_; }

    void burstSparkles(Vec2 origin, int count, float speed, float size, ColorF color);
    void spawnHeart(Vec2 origin, Vec2 vel, float size, ColorF color);
    void spawnSweat(Vec2 origin, Vec2 vel, float size);
    void spawnSleepZ(Vec2 origin, float size, ColorF color);
    void spawnShockLines(Vec2 origin, float radius, int count, ColorF color);
    void spawnMiniPeanut(Vec2 origin, Vec2 vel, float size);
    void spawnDroplets(Vec2 origin, int count, float speed, float size, ColorF color);
    void spawnClickRing(Vec2 origin, float startRadius, float endRadius, ColorF color);
    void spawnSpeedLine(Vec2 origin, Vec2 vel, float length, ColorF color);
    void spawnTelepathyWave(Vec2 origin, float startRadius, float endRadius, ColorF color);
    void spawnMusicNote(Vec2 origin, Vec2 vel, float size, ColorF color);
    void burstPlasma(Vec2 origin, Vec2 dir, int count, float speed, float size);
    void spawnSmokePuff(Vec2 origin, Vec2 vel, float size, ColorF color);
    void spawnPeanutCrumbs(Vec2 origin, int count, float speed, float size);

private:
    Particle* alloc();

    std::array<Particle, kMaxParticles> pool_{};
    size_t cursor_ = 0;
    size_t aliveCount_ = 0;
    Rng rng_{0xC0FFEE42u};
};

} // namespace ac
