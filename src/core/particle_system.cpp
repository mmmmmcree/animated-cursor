#include "particle_system.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace ac {

void ParticleSystem::clear() {
    for (auto& p : pool_) p.active = false;
    aliveCount_ = 0;
}

Particle* ParticleSystem::alloc() {
    for (size_t i = 0; i < kMaxParticles; ++i) {
        size_t idx = (cursor_ + i) % kMaxParticles;
        if (!pool_[idx].active) {
            cursor_ = (idx + 1) % kMaxParticles;
            pool_[idx] = Particle{};
            pool_[idx].active = true;
            return &pool_[idx];
        }
    }
    Particle* p = &pool_[cursor_];
    cursor_ = (cursor_ + 1) % kMaxParticles;
    *p = Particle{};
    p->active = true;
    return p;
}

void ParticleSystem::update(double dt) {
    float fdt = clampf(static_cast<float>(dt), 0.0f, 0.1f);
    size_t alive = 0;
    for (auto& p : pool_) {
        if (!p.active) continue;
        p.age += fdt;
        if (p.age >= p.lifetime) {
            p.active = false;
            continue;
        }
        if (p.type != ParticleType::ClickRing && p.type != ParticleType::TelepathyWave) {
            p.vel.y += p.gravity * fdt;
            if (p.drag > 0.0f) {
                float d = std::exp(-p.drag * fdt);
                p.vel.x *= d;
                p.vel.y *= d;
            }
            p.pos += p.vel * fdt;
            p.rotation += p.rotVel * fdt;
        }
        ++alive;
    }
    aliveCount_ = alive;
}

void ParticleSystem::burstSparkles(Vec2 origin, int count, float speed, float size, ColorF color) {
    for (int i = 0; i < count; ++i) {
        Particle* p = alloc();
        float ang = (kTau * static_cast<float>(i) / std::max(1, count)) + rng_.range(-0.35f, 0.35f);
        float spd = speed * rng_.range(0.55f, 1.25f);
        p->type = ParticleType::Sparkle4;
        p->pos = origin + Vec2{std::cos(ang) * 4.0f, std::sin(ang) * 4.0f};
        p->vel = {std::cos(ang) * spd, std::sin(ang) * spd - 22.0f};
        p->gravity = 45.0f;
        p->drag = 2.6f;
        p->size = size * rng_.range(0.75f, 1.3f);
        p->rotation = rng_.range(-0.3f, 0.3f);
        p->rotVel = rng_.range(-2.5f, 2.5f);
        p->lifetime = rng_.range(0.38f, 0.62f);
        p->color = color;
    }
    ++aliveCount_;
}

void ParticleSystem::spawnHeart(Vec2 origin, Vec2 vel, float size, ColorF color) {
    Particle* p = alloc();
    p->type = ParticleType::Heart;
    p->pos = origin;
    p->vel = vel;
    p->gravity = -18.0f;
    p->drag = 1.6f;
    p->size = size;
    p->rotation = rng_.range(-0.2f, 0.2f);
    p->rotVel = rng_.range(-0.8f, 0.8f);
    p->lifetime = 0.78f;
    p->color = color;
    ++aliveCount_;
}

void ParticleSystem::spawnSweat(Vec2 origin, Vec2 vel, float size) {
    Particle* p = alloc();
    p->type = ParticleType::SweatDrop;
    p->pos = origin;
    p->vel = vel;
    p->gravity = 160.0f;
    p->drag = 0.8f;
    p->size = size;
    p->lifetime = 0.58f;
    p->color = ColorF::fromHex(0x63C5FF, 0.95f);
    ++aliveCount_;
}

void ParticleSystem::spawnSleepZ(Vec2 origin, float size, ColorF color) {
    Particle* p = alloc();
    p->type = ParticleType::SleepZ;
    p->pos = origin;
    p->vel = {16.0f, -26.0f};
    p->gravity = -4.0f;
    p->drag = 0.3f;
    p->size = size;
    p->rotation = rng_.range(-0.18f, 0.12f);
    p->rotVel = 0.18f;
    p->lifetime = 1.65f;
    p->color = color;
    ++aliveCount_;
}

void ParticleSystem::spawnShockLines(Vec2 origin, float radius, int count, ColorF color) {
    for (int i = 0; i < count; ++i) {
        Particle* p = alloc();
        float ang = -kPi * 0.85f + (kPi * 0.7f * static_cast<float>(i) / std::max(1, count - 1));
        p->type = ParticleType::ShockLine;
        p->pos = origin + Vec2{std::cos(ang) * radius, std::sin(ang) * radius};
        p->vel = {std::cos(ang) * 28.0f, std::sin(ang) * 28.0f};
        p->drag = 4.0f;
        p->size = rng_.range(9.0f, 13.0f);
        p->rotation = ang;
        p->lifetime = 0.36f;
        p->color = color;
    }
    ++aliveCount_;
}

void ParticleSystem::spawnMiniPeanut(Vec2 origin, Vec2 vel, float size) {
    Particle* p = alloc();
    p->type = ParticleType::MiniPeanut;
    p->pos = origin;
    p->vel = vel;
    p->gravity = 260.0f;
    p->drag = 1.0f;
    p->size = size;
    p->rotation = rng_.range(0.0f, kTau);
    p->rotVel = rng_.range(-8.0f, 8.0f);
    p->lifetime = 0.85f;
    p->color = ColorF::fromHex(0xE8B978, 1.0f);
    ++aliveCount_;
}

void ParticleSystem::spawnDroplets(Vec2 origin, int count, float speed, float size, ColorF color) {
    for (int i = 0; i < count; ++i) {
        Particle* p = alloc();
        float ang = rng_.range(-kPi * 0.92f, -kPi * 0.08f);
        float spd = speed * rng_.range(0.6f, 1.25f);
        p->type = ParticleType::Droplet;
        p->pos = origin;
        p->vel = {std::cos(ang) * spd, std::sin(ang) * spd};
        p->gravity = 320.0f;
        p->drag = 1.1f;
        p->size = size * rng_.range(0.65f, 1.2f);
        p->lifetime = rng_.range(0.42f, 0.68f);
        p->color = color;
    }
    ++aliveCount_;
}

void ParticleSystem::spawnClickRing(Vec2 origin, float startRadius, float endRadius, ColorF color) {
    Particle* p = alloc();
    p->type = ParticleType::ClickRing;
    p->pos = origin;
    p->vel = {startRadius, endRadius};
    p->lifetime = 0.34f;
    p->size = 2.6f;
    p->color = color;
    ++aliveCount_;
}

void ParticleSystem::spawnSpeedLine(Vec2 origin, Vec2 vel, float length, ColorF color) {
    Particle* p = alloc();
    p->type = ParticleType::SpeedLine;
    p->pos = origin;
    p->vel = vel;
    p->rotation = std::atan2(vel.y, vel.x);
    p->size = length;
    p->lifetime = 0.22f;
    p->color = color;
    ++aliveCount_;
}

void ParticleSystem::spawnTelepathyWave(Vec2 origin, float startRadius, float endRadius, ColorF color) {
    Particle* p = alloc();
    p->type = ParticleType::TelepathyWave;
    p->pos = origin;
    p->vel = {startRadius, endRadius};
    p->lifetime = 0.56f;
    p->size = 2.4f;
    p->color = color;
    ++aliveCount_;
}

void ParticleSystem::spawnMusicNote(Vec2 origin, Vec2 vel, float size, ColorF color) {
    Particle* p = alloc();
    p->type = ParticleType::MusicNote;
    p->pos = origin;
    p->vel = vel;
    p->gravity = -22.0f;
    p->drag = 0.9f;
    p->size = size;
    p->rotation = rng_.range(-0.22f, 0.22f);
    p->rotVel = rng_.range(-1.2f, 1.2f);
    p->lifetime = 1.05f;
    p->color = color;
    ++aliveCount_;
}

void ParticleSystem::burstPlasma(Vec2 origin, Vec2 dir, int count, float speed, float size) {
    float baseAng = (length2(dir) > 0.01f) ? std::atan2(dir.y, dir.x) : -kPi * 0.5f;
    for (int i = 0; i < count; ++i) {
        Particle* p = alloc();
        float ang = baseAng + rng_.range(-0.75f, 0.75f);
        float spd = speed * rng_.range(0.55f, 1.35f);
        p->type = ParticleType::PlasmaSpark;
        p->pos = origin;
        p->vel = {std::cos(ang) * spd, std::sin(ang) * spd};
        p->gravity = 0.0f;
        p->drag = 3.2f;
        p->size = size * rng_.range(0.7f, 1.35f);
        p->lifetime = rng_.range(0.28f, 0.52f);
        p->color = (i % 2 == 0) ? ColorF::fromHex(0xB86BFF, 1.0f) : ColorF::fromHex(0x63E6FF, 1.0f);
    }
    ++aliveCount_;
}

void ParticleSystem::spawnSmokePuff(Vec2 origin, Vec2 vel, float size, ColorF color) {
    Particle* p = alloc();
    p->type = ParticleType::SmokePuff;
    p->pos = origin;
    p->vel = vel;
    p->gravity = -14.0f;
    p->drag = 1.4f;
    p->size = size;
    p->lifetime = 1.15f;
    p->color = color;
    ++aliveCount_;
}

void ParticleSystem::spawnPeanutCrumbs(Vec2 origin, int count, float speed, float size) {
    for (int i = 0; i < count; ++i) {
        Particle* p = alloc();
        float ang = rng_.range(-kPi * 0.9f, -kPi * 0.1f);
        float spd = speed * rng_.range(0.5f, 1.2f);
        p->type = ParticleType::PeanutCrumb;
        p->pos = origin;
        p->vel = {std::cos(ang) * spd, std::sin(ang) * spd};
        p->gravity = 240.0f;
        p->drag = 1.0f;
        p->size = size * rng_.range(0.7f, 1.25f);
        p->rotation = rng_.range(0.0f, kTau);
        p->rotVel = rng_.range(-6.0f, 6.0f);
        p->lifetime = rng_.range(0.35f, 0.6f);
        p->color = (i % 2 == 0) ? ColorF::fromHex(0xE8B978, 1.0f) : ColorF::fromHex(0xC98D46, 1.0f);
    }
    ++aliveCount_;
}

void ParticleSystem::render(Canvas2D& canvas) const {
    if (aliveCount_ == 0) return;

    for (const auto& p : pool_) {
        if (!p.active) continue;
        float t = clampf(p.age / p.lifetime, 0.0f, 1.0f);
        float alpha = p.color.a * (1.0f - smoothstep(0.55f, 1.0f, t));
        if (alpha <= 0.01f) continue;

        float pop = (t < 0.18f) ? easeOutBack(t / 0.18f) : 1.0f;
        float s = p.size * pop * (1.0f - 0.35f * smoothstep(0.6f, 1.0f, t));
        ColorF col = p.color.withAlpha(alpha);

        canvas.pushTransform();
        canvas.concatTransform(Mat2D::translate(p.pos.x, p.pos.y));
        if (p.type != ParticleType::ClickRing && p.type != ParticleType::TelepathyWave && std::abs(p.rotation) > 1e-4f) {
            canvas.concatTransform(Mat2D::rotate(p.rotation));
        }

        switch (p.type) {
        case ParticleType::Sparkle4: {
            float rIn = s * 0.28f;
            const Vec2 star[8] = {
                {0, -s}, {rIn, -rIn}, {s, 0}, {rIn, rIn},
                {0, s}, {-rIn, rIn}, {-s, 0}, {-rIn, -rIn}
            };
            canvas.fillPolygon(star, 8, col);
            canvas.fillCircle({0, 0}, s * 0.20f, ColorF{1.0f, 1.0f, 1.0f, alpha * 0.9f});
            break;
        }
        case ParticleType::Heart: {
            Vec2 pts[16];
            for (int i = 0; i < 16; ++i) {
                float a = kTau * static_cast<float>(i) / 16.0f;
                float hx = 16.0f * std::pow(std::sin(a), 3.0f);
                float hy = -(13.0f * std::cos(a) - 5.0f * std::cos(2.0f * a)
                           - 2.0f * std::cos(3.0f * a) - std::cos(4.0f * a));
                pts[i] = {hx * (s / 17.0f), hy * (s / 17.0f)};
            }
            canvas.fillPolygon(pts, 16, col);
            break;
        }
        case ParticleType::SweatDrop: {
            const Vec2 drop[8] = {
                {0, -s},
                {s * 0.45f, -s * 0.25f},
                {s * 0.62f, s * 0.35f},
                {s * 0.36f, s * 0.78f},
                {0, s * 0.88f},
                {-s * 0.36f, s * 0.78f},
                {-s * 0.62f, s * 0.35f},
                {-s * 0.45f, -s * 0.25f}
            };
            canvas.fillPolygon(drop, 8, col);
            canvas.fillEllipse({-s * 0.2f, s * 0.24f}, s * 0.16f, s * 0.24f, ColorF{1, 1, 1, alpha * 0.85f});
            break;
        }
        case ParticleType::ShockLine: {
            canvas.drawLine({-s * 0.5f, 0}, {s * 0.5f, 0}, 2.6f, col);
            break;
        }
        case ParticleType::SleepZ: {
            float hs = s * 0.48f;
            float stroke = std::max(1.8f, s * 0.18f);
            ColorF halo{1.0f, 1.0f, 1.0f, alpha * 0.85f};
            const Vec2 zPts[4] = {{-hs, -hs}, {hs, -hs}, {-hs, hs}, {hs, hs}};
            canvas.strokePolygon(zPts, 4, stroke + 2.0f, halo, false);
            canvas.strokePolygon(zPts, 4, stroke, col, false);
            break;
        }
        case ParticleType::MiniPeanut: {
            ColorF outline{0.32f, 0.20f, 0.10f, alpha};
            canvas.fillEllipse({-s * 0.35f, 0}, s * 0.48f, s * 0.42f, outline);
            canvas.fillEllipse({s * 0.35f, 0}, s * 0.46f, s * 0.40f, outline);
            canvas.fillEllipse({-s * 0.35f, 0}, s * 0.36f, s * 0.30f, col);
            canvas.fillEllipse({s * 0.35f, 0}, s * 0.34f, s * 0.28f, col);
            break;
        }
        case ParticleType::Droplet: {
            canvas.fillEllipse({0, 0}, s * 0.6f, s * 0.75f, col);
            canvas.fillEllipse({-s * 0.18f, -s * 0.2f}, s * 0.18f, s * 0.22f, ColorF{1, 1, 1, alpha * 0.7f});
            break;
        }
        case ParticleType::ClickRing: {
            float r = lerpf(p.vel.x, p.vel.y, smoothstep(0.0f, 1.0f, t));
            canvas.strokeCircle({0, 0}, r, p.size * (1.0f - t * 0.65f), col);
            break;
        }
        case ParticleType::SpeedLine: {
            canvas.drawLine({-s * 0.5f, 0}, {s * 0.5f, 0}, 2.2f, col);
            break;
        }
        case ParticleType::TelepathyWave: {
            float r = lerpf(p.vel.x, p.vel.y, smoothstep(0.0f, 1.0f, t));
            canvas.strokeCircle({0, 0}, r, p.size * (1.0f - t * 0.55f), col);
            break;
        }
        case ParticleType::MusicNote: {
            canvas.fillEllipse({-s * 0.22f, s * 0.34f}, s * 0.34f, s * 0.24f, col);
            canvas.drawLine({s * 0.08f, s * 0.28f}, {s * 0.08f, -s * 0.56f}, std::max(1.8f, s * 0.16f), col);
            canvas.drawCubicBezier(
                {s * 0.08f, -s * 0.56f},
                {s * 0.56f, -s * 0.44f},
                {s * 0.58f, -s * 0.06f},
                {s * 0.30f, s * 0.02f},
                std::max(1.8f, s * 0.16f), col, 8);
            break;
        }
        case ParticleType::PlasmaSpark: {
            canvas.fillCircle({0, 0}, s * 1.15f, col.withAlpha(alpha * 0.42f));
            canvas.fillCircle({0, 0}, s * 0.55f, ColorF{0.92f, 0.98f, 1.0f, alpha});
            break;
        }
        case ParticleType::SmokePuff: {
            float grow = 0.7f + t * 0.9f;
            canvas.fillCircle({0, 0}, p.size * grow, p.color.withAlpha(p.color.a * (1.0f - t)));
            break;
        }
        case ParticleType::PeanutCrumb: {
            canvas.fillEllipse({0, 0}, s * 0.55f, s * 0.42f, col);
            break;
        }
        }

        canvas.popTransform();
    }
}

} // namespace ac
