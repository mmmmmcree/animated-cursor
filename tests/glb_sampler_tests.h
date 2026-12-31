#pragma once

void testGlbAnimationSampler() {
    // One rigid triangle. Its non-joint parent comes after the mesh in the
    // node array, so an index-order traversal would ignore its transform.
    std::string json = R"({
        "asset":{"version":"2.0"}, "scene":0, "scenes":[{"nodes":[1]}],
        "nodes":[{"mesh":0,"translation":[1,0,0]},{"children":[0]}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
        "buffers":[{"byteLength":196}],
        "bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":160}],
        "accessors":[
          {"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},
          {"bufferView":1,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[2]},
          {"bufferView":1,"byteOffset":8,"componentType":5126,"count":2,"type":"VEC3"},
          {"bufferView":1,"byteOffset":32,"componentType":5126,"count":2,"type":"VEC4"},
          {"bufferView":1,"byteOffset":64,"componentType":5126,"count":6,"type":"VEC3"},
          {"bufferView":1,"byteOffset":136,"componentType":5126,"count":2,"type":"VEC3"}
        ],
        "animations":[
          {"name":"Pose","samplers":[
            {"input":1,"output":2,"interpolation":"STEP"},
            {"input":1,"output":3,"interpolation":"LINEAR"},
            {"input":1,"output":4,"interpolation":"CUBICSPLINE"},
            {"input":1,"output":5}
          ],"channels":[
            {"sampler":3,"target":{"node":0,"path":"translation"}},
            {"sampler":1,"target":{"node":1,"path":"rotation"}},
            {"sampler":0,"target":{"node":1,"path":"translation"}},
            {"sampler":2,"target":{"node":1,"path":"scale"}}
          ]},
          {"name":"Slide","samplers":[{"input":1,"output":5}],
           "channels":[{"sampler":0,"target":{"node":0,"path":"translation"}}]}
        ]
    })";
    while (json.size() % 4) json += ' ';
    constexpr float h = 0.7071067812f;
    const float data[]{
        0,0,0, 1,0,0, 0,1,0,          // Positions.
        0,2,                            // Seconds.
        2,0,0, 8,0,0,                  // Parent step translation.
        0,0,0,1, 0,0,-h,-h,            // Negated quaternion for +90 degrees around Z.
        0,0,0, 1,1,1, 3,0,0,           // Scale key 0 (in tangent, value, out tangent).
        1,0,0, 3,1,1, 0,0,0,           // Scale key 1.
        1,0,0, 3,0,0                   // Child linear translation.
    };
    static_assert(sizeof(data) == 196);
    std::vector<uint8_t> bytes;
    auto append = [&](uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) bytes.push_back(static_cast<uint8_t>(value >> shift));
    };
    const auto len = static_cast<uint32_t>(json.size());
    constexpr uint32_t binLength = sizeof(data);
    append(0x46546C67); append(2); append(28 + len + binLength);
    append(len); append(0x4E4F534A);
    bytes.insert(bytes.end(), json.begin(), json.end());
    append(binLength); append(0x004E4942);
    for (float f : data) append(std::bit_cast<uint32_t>(f));

    GlbModel model;
    EXPECT(loadGlbFromMemory(bytes.data(), bytes.size(), {}, model));
    EXPECT(model.animations.size() == 2);
    if (model.animations.size() != 2) return;
    EXPECT(model.animations[0].durationSec == 2.0f);
    std::array<float, 64 * 16> m{};
    uint32_t count = 0;
    auto nearValue = [](float a, float b) { return std::abs(a - b) < 0.0001f; };
    EXPECT(sampleGlbAnimation(model, 0, 1, false, m, count));
    EXPECT(count == 1);
    // Hermite midpoint = 2 + (3 - 1) * 2 seconds / 8. The rotation travels +45 degrees.
    EXPECT(nearValue(m[0], 2.5f * h) && nearValue(m[1], 2.5f * h));
    EXPECT(nearValue(m[4], -h) && nearValue(m[5], h));
    EXPECT(nearValue(m[12], 2 + 5 * h) && nearValue(m[13], 5 * h));
    EXPECT(sampleGlbAnimation(model, 0, 2, false, m, count));
    EXPECT(nearValue(m[12], 8) && nearValue(m[13], 9));
    EXPECT(sampleGlbAnimation(model, 0, 2, true, m, count));
    EXPECT(nearValue(m[12], 3) && nearValue(m[13], 0));
    EXPECT(sampleGlbAnimation(model, 1, 9, false, m, count));
    EXPECT(nearValue(m[12], 3) && nearValue(m[13], 0));

    // Blend local transforms before composition. The outgoing clip has no parent channels.
    GlbBlendFrom previous{1, 0, false, 0.25f};
    EXPECT(sampleGlbAnimation(model, 0, 2, false, m, count, nullptr, &previous));
    EXPECT(nearValue(m[12], 6 + 6.25f * 0.38268343f));  // cos(67.5 degrees)
    EXPECT(nearValue(m[13], 6.25f * 0.92387953f));      // sin(67.5 degrees)
    previous.clipIndex = 2;
    EXPECT(!sampleGlbAnimation(model, 0, 0, false, m, count, nullptr, &previous));
    EXPECT(!sampleGlbAnimation(model, 2, 0, false, m, count));
    EXPECT(!sampleGlbAnimation(model, 0, NAN, true, m, count));

    // Keep all chunk lengths valid when corrupting individual animation fields.
    auto rejects = [&](const char* field, char replacement) {
        auto at = json.find(field);
        EXPECT(at != std::string::npos);
        if (at == std::string::npos) return;
        auto bad = bytes;
        bad[20 + at] = static_cast<uint8_t>(replacement);
        GlbModel invalid;
        EXPECT(!loadGlbFromMemory(bad.data(), bad.size(), {}, invalid));
    };
    rejects("STEP", 'X');
    rejects(R"(6,"type":"VEC3")", '5');
    rejects(R"(1,"path":"scale")", '9');
    rejects(R"(0]}])", '1');  // A node cannot be its own parent.
    // Duplicate the first timestamp without changing the accessor length.
    for (size_t i = 0; i < 4; ++i) bytes[28 + len + 40 + i] = 0;
    GlbModel duplicate;
    EXPECT(!loadGlbFromMemory(bytes.data(), bytes.size(), {}, duplicate));
    std::cout << "[PASS] testGlbAnimationSampler\n";
}
