#include "model3d_theme.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace ac {

namespace {

using State = Model3DState;

std::string actionKey(std::string_view name) {
    // Blender and other exporters often emit "Armature|Run" or "Run.001".
    name.remove_prefix(name.find_last_of('|') + 1);
    auto dot = name.find_last_of('.');
    if (dot != name.npos && name.size() - dot == 4 &&
        name.find_first_not_of("0123456789", dot + 1) == name.npos) {
        name = name.substr(0, dot);
    }
    std::string key;
    for (char c : name) {
        if (c == ' ' || c == '_' || c == '-') continue;
        key += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }
    return key;
}

bool isLoop(State state) {
    return state == State::Idle || state == State::Walk || state == State::Run ||
           state == State::Sit || state == State::Sleep || state == State::Loading;
}

} // namespace

void Model3DTheme::bindClips() {
    clips_.fill(-1);
    clip_ = {};
    outgoing_ = {};
    if (model_.animations.empty()) return;
    static constexpr struct { State state; std::string_view name; } names[] = {
        {State::Idle, "idle"}, {State::Idle, "stand"}, {State::Idle, "breathing"},
        {State::Walk, "walk"}, {State::Walk, "walking"},
        {State::Run, "run"}, {State::Run, "running"}, {State::Run, "sprint"},
        {State::PouncePrep, "pounceprep"}, {State::PouncePrep, "jumpprep"},
        {State::PounceAir, "pounceair"}, {State::PounceAir, "jump"},
        {State::PounceLand, "pounceland"}, {State::PounceLand, "land"},
        {State::SkidTurn, "skidturn"}, {State::SkidTurn, "turn"},
        {State::Sit, "sit"}, {State::Sleep, "sleep"}, {State::Wake, "wake"},
        {State::Loading, "loading"}, {State::Loading, "wait"},
        {State::SoftPetDance, "softpetdance"}, {State::SoftPetDance, "dance"},
        {State::SoftPetDance, "pet"}, {State::SpinFall, "spinfall"}, {State::SpinFall, "shake"},
        {State::ClickWave, "clickwave"}, {State::ClickWave, "click"}, {State::ClickWave, "wave"},
        {State::Roll, "roll"}, {State::WheelSpin, "wheelspin"}, {State::WheelSpin, "spin"}
    };
    std::vector<std::string> keys;
    for (const auto& animation : model_.animations) keys.push_back(actionKey(animation.name));
    for (auto [state, name] : names) {
        int& slot = clips_[static_cast<size_t>(state)];
        if (slot >= 0) continue;
        const auto it = std::find(keys.begin(), keys.end(), name);
        if (it != keys.end()) slot = static_cast<int>(it - keys.begin());
    }
    // Preserve an unnamed export as a playable default. Never loop a lone click or jump.
    if (std::all_of(clips_.begin(), clips_.end(), [](int c) { return c < 0; })) {
        clips_[static_cast<size_t>(State::Idle)] = 0;
    }
    auto& walk = clips_[static_cast<size_t>(State::Walk)];
    auto& run = clips_[static_cast<size_t>(State::Run)];
    if (walk < 0) walk = run;
    if (run < 0) run = walk;
    clip_ = clipFor(state_, 0.0f);
}

Model3DTheme::ClipFrame Model3DTheme::clipFor(State state, float seconds) const {
    if (model_.animations.empty() || state >= State::Count) return {};
    int index = clips_[static_cast<size_t>(state)];
    if (index < 0) {
        // Reuse Idle for quiet states. Missing locomotion/gestures use the
        // built-in procedural rig, so a partial library still responds to input.
        if (state == State::Sit || state == State::Sleep || state == State::Loading) {
            index = clips_[static_cast<size_t>(State::Idle)];
        }
    }
    return {index, seconds, isLoop(state)};
}

float Model3DTheme::actionDuration(State state, float fallback) const {
    const auto frame = clipFor(state, 0);
    if (frame.index < 0) return fallback;
    const float duration = model_.animations[frame.index].durationSec;
    return duration > 0 ? duration : fallback;
}

void Model3DTheme::advanceClip(float dt, bool restart) {
    if (model_.animations.empty()) return;
    ClipFrame next = clipFor(state_, 0.0f);
    if (next.index != clip_.index || (restart && next.index >= 0)) {
        const bool fade = next.index >= 0 && clip_.index >= 0;
        outgoing_ = {static_cast<size_t>(std::max(clip_.index, 0)), clip_.seconds,
                     clip_.loop, fade ? 1.0f : 0.0f};
        crossfadeTime_ = 0;
        crossfadeDuration_ = fade ? std::min(0.12f, model_.animations[next.index].durationSec * 0.25f) : 0;
        clip_ = next;
    } else if (clip_.index >= 0) {
        const float duration = model_.animations[clip_.index].durationSec;
        clip_.seconds += dt;
        if (clip_.seconds > duration && duration > 0) {
            clip_.seconds = clip_.loop ? std::fmod(clip_.seconds, duration) : duration;
        }
    }
    if (outgoing_.weight > 0) {
        outgoing_.timeSec += dt;
        crossfadeTime_ += dt;
        outgoing_.weight = crossfadeTime_ < crossfadeDuration_
            ? 1.0f - smoothstep(0.0f, crossfadeDuration_, crossfadeTime_) : 0.0f;
    }
}

} // namespace ac
