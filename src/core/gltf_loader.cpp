#include "core/gltf_loader.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <string_view>
#include <unordered_map>

namespace ac {

namespace {

constexpr uint32_t kGlbMagic = 0x46546C67u;      // "glTF"
constexpr uint32_t kGlbVersion = 2u;
constexpr uint32_t kChunkTypeJson = 0x4E4F534Au; // "JSON"
constexpr uint32_t kChunkTypeBin = 0x004E4942u;  // "BIN\0"

constexpr uint32_t kCompByte = 5120u;
constexpr uint32_t kCompUByte = 5121u;
constexpr uint32_t kCompShort = 5122u;
constexpr uint32_t kCompUShort = 5123u;
constexpr uint32_t kCompUInt = 5125u;
constexpr uint32_t kCompFloat = 5126u;

constexpr size_t kMaxJsonDepth = 128;
constexpr size_t kMaxAccessorCount = 5000000u;
constexpr uint32_t kMaxSkinJoints = 64u;

std::atomic<uint64_t> gNextTexId{0x2000000000000001ULL};
std::atomic<uint64_t> gNextMeshId{0x2800000000000001ULL};

using Mat4 = std::array<float, 16>;

void setErr(std::string* outError, const std::string& msg) {
    if (outError) *outError = msg;
}

uint16_t readU16LE(const uint8_t* p) {
    uint16_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint32_t readU32LE(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

int8_t readI8(const uint8_t* p) {
    int8_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

int16_t readI16LE(const uint8_t* p) {
    int16_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

float readF32LE(const uint8_t* p) {
    float v = 0.0f;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

void appendU32LE(std::vector<uint8_t>& buf, uint32_t v) {
    const size_t pos = buf.size();
    buf.resize(pos + 4u);
    std::memcpy(buf.data() + pos, &v, 4u);
}

void appendU16LE(std::vector<uint8_t>& buf, uint16_t v) {
    const size_t pos = buf.size();
    buf.resize(pos + 2u);
    std::memcpy(buf.data() + pos, &v, 2u);
}

void appendF32LE(std::vector<uint8_t>& buf, float v) {
    const size_t pos = buf.size();
    buf.resize(pos + 4u);
    std::memcpy(buf.data() + pos, &v, 4u);
}

Mat4 mat4Identity() {
    return {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
}

Mat4 mat4Mul(const Mat4& a, const Mat4& b) {
    Mat4 out{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a[k * 4 + row] * b[col * 4 + k];
            }
            out[col * 4 + row] = sum;
        }
    }
    return out;
}

Mat4 mat4FromTRS(const float t[3], const float q[4], const float s[3]) {
    const float qx = q[0], qy = q[1], qz = q[2], qw = q[3];
    const float xx = qx * qx, yy = qy * qy, zz = qz * qz;
    const float xy = qx * qy, xz = qx * qz, yz = qy * qz;
    const float wx = qw * qx, wy = qw * qy, wz = qw * qz;

    Mat4 m{};
    m[0] = (1.0f - 2.0f * (yy + zz)) * s[0];
    m[1] = (2.0f * (xy + wz)) * s[0];
    m[2] = (2.0f * (xz - wy)) * s[0];
    m[3] = 0.0f;

    m[4] = (2.0f * (xy - wz)) * s[1];
    m[5] = (1.0f - 2.0f * (xx + zz)) * s[1];
    m[6] = (2.0f * (yz + wx)) * s[1];
    m[7] = 0.0f;

    m[8] = (2.0f * (xz + wy)) * s[2];
    m[9] = (2.0f * (yz - wx)) * s[2];
    m[10] = (1.0f - 2.0f * (xx + yy)) * s[2];
    m[11] = 0.0f;

    m[12] = t[0];
    m[13] = t[1];
    m[14] = t[2];
    m[15] = 1.0f;
    return m;
}

void decomposeMat4ToTRS(const Mat4& m, float t[3], float q[4], float s[3]) {
    t[0] = m[12];
    t[1] = m[13];
    t[2] = m[14];

    const float sx = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
    const float sy = std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);
    const float sz = std::sqrt(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]);
    s[0] = sx > 1e-8f ? sx : 1.0f;
    s[1] = sy > 1e-8f ? sy : 1.0f;
    s[2] = sz > 1e-8f ? sz : 1.0f;

    const float m00 = m[0] / s[0], m10 = m[1] / s[0], m20 = m[2] / s[0];
    const float m01 = m[4] / s[1], m11 = m[5] / s[1], m21 = m[6] / s[1];
    const float m02 = m[8] / s[2], m12 = m[9] / s[2], m22 = m[10] / s[2];

    const float trace = m00 + m11 + m22;
    if (trace > 0.0f) {
        const float k = std::sqrt(trace + 1.0f) * 2.0f;
        q[3] = 0.25f * k;
        q[0] = (m21 - m12) / k;
        q[1] = (m02 - m20) / k;
        q[2] = (m10 - m01) / k;
    } else if (m00 > m11 && m00 > m22) {
        const float k = std::sqrt(std::max(0.0f, 1.0f + m00 - m11 - m22)) * 2.0f;
        q[3] = (m21 - m12) / k;
        q[0] = 0.25f * k;
        q[1] = (m01 + m10) / k;
        q[2] = (m02 + m20) / k;
    } else if (m11 > m22) {
        const float k = std::sqrt(std::max(0.0f, 1.0f + m11 - m00 - m22)) * 2.0f;
        q[3] = (m02 - m20) / k;
        q[0] = (m01 + m10) / k;
        q[1] = 0.25f * k;
        q[2] = (m12 + m21) / k;
    } else {
        const float k = std::sqrt(std::max(0.0f, 1.0f + m22 - m00 - m11)) * 2.0f;
        q[3] = (m10 - m01) / k;
        q[0] = (m02 + m20) / k;
        q[1] = (m12 + m21) / k;
        q[2] = 0.25f * k;
    }

    const float qLen = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (qLen > 1e-8f) {
        for (int i = 0; i < 4; ++i) q[i] /= qLen;
    } else {
        q[0] = 0.0f; q[1] = 0.0f; q[2] = 0.0f; q[3] = 1.0f;
    }
}

void transformPoint(const Mat4& m, float& x, float& y, float& z) {
    const float nx = m[0] * x + m[4] * y + m[8] * z + m[12];
    const float ny = m[1] * x + m[5] * y + m[9] * z + m[13];
    const float nz = m[2] * x + m[6] * y + m[10] * z + m[14];
    x = nx; y = ny; z = nz;
}

void computeNormalMatrix3x3(const Mat4& m, float out[9]) {
    // Cofactor matrix of upper-left 3x3 (same direction as inverse-transpose, sign preserved for det > 0).
    const float a00 = m[0], a01 = m[4], a02 = m[8];
    const float a10 = m[1], a11 = m[5], a12 = m[9];
    const float a20 = m[2], a21 = m[6], a22 = m[10];
    const float det = a00 * (a11 * a22 - a12 * a21)
                    - a01 * (a10 * a22 - a12 * a20)
                    + a02 * (a10 * a21 - a11 * a20);
    const float sign = (det < 0.0f) ? -1.0f : 1.0f;
    out[0] = sign * (a11 * a22 - a12 * a21);
    out[1] = sign * (a12 * a20 - a10 * a22);
    out[2] = sign * (a10 * a21 - a11 * a20);
    out[3] = sign * (a02 * a21 - a01 * a22);
    out[4] = sign * (a00 * a22 - a02 * a20);
    out[5] = sign * (a01 * a20 - a00 * a21);
    out[6] = sign * (a01 * a12 - a02 * a11);
    out[7] = sign * (a02 * a10 - a00 * a12);
    out[8] = sign * (a00 * a11 - a01 * a10);
}

void transformNormal(const float nMat[9], float& nx, float& ny, float& nz) {
    const float ox = nMat[0] * nx + nMat[1] * ny + nMat[2] * nz;
    const float oy = nMat[3] * nx + nMat[4] * ny + nMat[5] * nz;
    const float oz = nMat[6] * nx + nMat[7] * ny + nMat[8] * nz;
    const float len = std::sqrt(ox * ox + oy * oy + oz * oz);
    if (len > 1e-8f) {
        nx = ox / len; ny = oy / len; nz = oz / len;
    } else {
        nx = 0.0f; ny = 1.0f; nz = 0.0f;
    }
}

// ---------- Self-Contained JSON Parser ----------

struct JsonValue {
    enum class Type : uint8_t { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolVal = false;
    double numVal = 0.0;
    std::string strVal;
    std::vector<JsonValue> arrVal;
    std::unordered_map<std::string, JsonValue> objVal;

    bool isNull() const { return type == Type::Null; }
    bool isBool() const { return type == Type::Bool; }
    bool isNumber() const { return type == Type::Number; }
    bool isString() const { return type == Type::String; }
    bool isArray() const { return type == Type::Array; }
    bool isObject() const { return type == Type::Object; }

    const JsonValue* get(const char* key) const {
        if (type != Type::Object) return nullptr;
        auto it = objVal.find(key);
        return (it != objVal.end()) ? &it->second : nullptr;
    }

    int asInt(int def = 0) const {
        if (!isNumber() || !std::isfinite(numVal)) return def;
        const double clamped = std::clamp(numVal,
            static_cast<double>(std::numeric_limits<int>::min()),
            static_cast<double>(std::numeric_limits<int>::max()));
        return static_cast<int>(std::llround(clamped));
    }
    uint32_t asUInt(uint32_t def = 0) const {
        if (!isNumber() || !std::isfinite(numVal) || numVal < 0.0) return def;
        const double clamped = std::min(numVal, static_cast<double>(std::numeric_limits<uint32_t>::max()));
        return static_cast<uint32_t>(std::llround(clamped));
    }
    float asFloat(float def = 0.0f) const { return isNumber() ? static_cast<float>(numVal) : def; }
    bool asBool(bool def = false) const { return isBool() ? boolVal : def; }
    const std::string& asString() const { return strVal; }

    int getInt(const char* key, int def = -1) const {
        const JsonValue* v = get(key);
        return (v && v->isNumber()) ? v->asInt(def) : def;
    }
    float getFloat(const char* key, float def = 0.0f) const {
        const JsonValue* v = get(key);
        return (v && v->isNumber()) ? v->asFloat(def) : def;
    }
    bool getBool(const char* key, bool def = false) const {
        const JsonValue* v = get(key);
        return (v && v->isBool()) ? v->boolVal : def;
    }
    std::string getString(const char* key) const {
        const JsonValue* v = get(key);
        return (v && v->isString()) ? v->strVal : std::string{};
    }
};

class JsonParser {
public:
    JsonParser(const char* data, size_t size) : data_(data), size_(size) {}

    bool parse(JsonValue& out, std::string* outError) {
        skipWs();
        if (!parseValue(out, 0, outError)) return false;
        skipWs();
        if (pos_ != size_) {
            return fail(outError, "Unexpected trailing characters in JSON");
        }
        return true;
    }

private:
    bool fail(std::string* outError, const std::string& msg) const {
        setErr(outError, msg + " at byte " + std::to_string(pos_));
        return false;
    }

    void skipWs() {
        while (pos_ < size_) {
            const char c = data_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    bool parseHex4(uint32_t& out) {
        if (pos_ + 4 > size_) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = data_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(10 + c - 'A');
            else return false;
        }
        out = v;
        return true;
    }

    static void appendUtf8(std::string& dst, uint32_t cp) {
        if (cp <= 0x7Fu) {
            dst.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            dst.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            dst.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0x10FFFFu) {
            dst.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            dst.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool parseString(std::string& out, std::string* outError) {
        if (pos_ >= size_ || data_[pos_] != '"') return fail(outError, "Expected '\"'");
        ++pos_;
        out.clear();
        while (pos_ < size_) {
            const unsigned char uc = static_cast<unsigned char>(data_[pos_++]);
            if (uc == '"') return true;
            if (uc < 0x20u) return fail(outError, "Unescaped control char in string");
            if (uc != '\\') {
                out.push_back(static_cast<char>(uc));
                continue;
            }
            if (pos_ >= size_) return fail(outError, "Unterminated escape");
            const char esc = data_[pos_++];
            switch (esc) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!parseHex4(cp)) return fail(outError, "Invalid \\uXXXX escape");
                    if (cp >= 0xD800u && cp <= 0xDBFFu) {
                        if (pos_ + 2 > size_ || data_[pos_] != '\\' || data_[pos_ + 1] != 'u') {
                            return fail(outError, "Missing low surrogate");
                        }
                        pos_ += 2;
                        uint32_t lo = 0;
                        if (!parseHex4(lo) || lo < 0xDC00u || lo > 0xDFFFu) {
                            return fail(outError, "Invalid low surrogate");
                        }
                        cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default:
                    return fail(outError, "Unknown string escape");
            }
        }
        return fail(outError, "Unterminated string");
    }

    bool parseNumber(double& out, std::string* outError) {
        double sign = 1.0;
        if (pos_ < size_ && data_[pos_] == '-') {
            sign = -1.0;
            ++pos_;
        }
        if (pos_ >= size_) return fail(outError, "Invalid number");

        double mant = 0.0;
        int digits = 0;
        if (data_[pos_] == '0') {
            ++pos_;
            digits = 1;
        } else if (data_[pos_] >= '1' && data_[pos_] <= '9') {
            while (pos_ < size_ && data_[pos_] >= '0' && data_[pos_] <= '9') {
                mant = mant * 10.0 + static_cast<double>(data_[pos_++] - '0');
                ++digits;
            }
        } else {
            return fail(outError, "Invalid number digit");
        }

        int expAdjust = 0;
        if (pos_ < size_ && data_[pos_] == '.') {
            ++pos_;
            int fracDigits = 0;
            while (pos_ < size_ && data_[pos_] >= '0' && data_[pos_] <= '9') {
                if (digits < 18) {
                    mant = mant * 10.0 + static_cast<double>(data_[pos_] - '0');
                    --expAdjust;
                    ++digits;
                }
                ++pos_;
                ++fracDigits;
            }
            if (fracDigits == 0) return fail(outError, "Expected fraction digit");
        }

        int expVal = 0;
        if (pos_ < size_ && (data_[pos_] == 'e' || data_[pos_] == 'E')) {
            ++pos_;
            int expSign = 1;
            if (pos_ < size_ && (data_[pos_] == '+' || data_[pos_] == '-')) {
                expSign = (data_[pos_] == '-') ? -1 : 1;
                ++pos_;
            }
            int expDigits = 0;
            while (pos_ < size_ && data_[pos_] >= '0' && data_[pos_] <= '9') {
                if (expVal < 10000) expVal = expVal * 10 + (data_[pos_] - '0');
                ++pos_;
                ++expDigits;
            }
            if (expDigits == 0) return fail(outError, "Expected exponent digit");
            expVal *= expSign;
        }

        const int totalExp = std::clamp(expVal + expAdjust, -324, 308);
        out = sign * mant * std::pow(10.0, static_cast<double>(totalExp));
        return true;
    }

    bool parseLiteral(const char* lit, size_t len) {
        if (pos_ + len > size_ || std::memcmp(data_ + pos_, lit, len) != 0) return false;
        pos_ += len;
        return true;
    }

    bool parseArray(JsonValue& out, size_t depth, std::string* outError) {
        ++pos_; // '['
        out.type = JsonValue::Type::Array;
        skipWs();
        if (pos_ < size_ && data_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < size_) {
            JsonValue elem;
            if (!parseValue(elem, depth + 1, outError)) return false;
            out.arrVal.push_back(std::move(elem));
            skipWs();
            if (pos_ >= size_) break;
            if (data_[pos_] == ']') {
                ++pos_;
                return true;
            }
            if (data_[pos_] != ',') return fail(outError, "Expected ',' or ']' in array");
            ++pos_;
            skipWs();
        }
        return fail(outError, "Unterminated array");
    }

    bool parseObject(JsonValue& out, size_t depth, std::string* outError) {
        ++pos_; // '{'
        out.type = JsonValue::Type::Object;
        skipWs();
        if (pos_ < size_ && data_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < size_) {
            std::string key;
            if (!parseString(key, outError)) return false;
            skipWs();
            if (pos_ >= size_ || data_[pos_] != ':') return fail(outError, "Expected ':' in object");
            ++pos_;
            skipWs();
            JsonValue val;
            if (!parseValue(val, depth + 1, outError)) return false;
            out.objVal.insert_or_assign(std::move(key), std::move(val));
            skipWs();
            if (pos_ >= size_) break;
            if (data_[pos_] == '}') {
                ++pos_;
                return true;
            }
            if (data_[pos_] != ',') return fail(outError, "Expected ',' or '}' in object");
            ++pos_;
            skipWs();
        }
        return fail(outError, "Unterminated object");
    }

    bool parseValue(JsonValue& out, size_t depth, std::string* outError) {
        if (depth > kMaxJsonDepth) return fail(outError, "JSON nesting too deep");
        skipWs();
        if (pos_ >= size_) return fail(outError, "Unexpected end of JSON");
        const char c = data_[pos_];
        if (c == '{') return parseObject(out, depth, outError);
        if (c == '[') return parseArray(out, depth, outError);
        if (c == '"') {
            out.type = JsonValue::Type::String;
            return parseString(out.strVal, outError);
        }
        if (c == 't') {
            if (!parseLiteral("true", 4)) return fail(outError, "Invalid literal");
            out.type = JsonValue::Type::Bool;
            out.boolVal = true;
            return true;
        }
        if (c == 'f') {
            if (!parseLiteral("false", 5)) return fail(outError, "Invalid literal");
            out.type = JsonValue::Type::Bool;
            out.boolVal = false;
            return true;
        }
        if (c == 'n') {
            if (!parseLiteral("null", 4)) return fail(outError, "Invalid literal");
            out.type = JsonValue::Type::Null;
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            out.type = JsonValue::Type::Number;
            return parseNumber(out.numVal, outError);
        }
        return fail(outError, "Unexpected character in JSON");
    }

    const char* data_;
    size_t size_;
    size_t pos_ = 0;
};

// ---------- glTF Helper Structs ----------

struct GltfBufferView {
    int buffer = 0;
    size_t byteOffset = 0;
    size_t byteLength = 0;
    size_t byteStride = 0;
};

struct GltfAccessor {
    int bufferView = -1;
    size_t byteOffset = 0;
    uint32_t componentType = 0;
    bool normalized = false;
    size_t count = 0;
    int numComponents = 0;
};

struct GltfNode {
    std::string name;
    int parent = -1;
    int mesh = -1;
    int skin = -1;
    std::vector<int> children;
    float t[3]{0.0f, 0.0f, 0.0f};
    float q[4]{0.0f, 0.0f, 0.0f, 1.0f};
    float s[3]{1.0f, 1.0f, 1.0f};
    Mat4 localMat = mat4Identity();
    Mat4 worldMat = mat4Identity();
};

struct GltfSkin {
    std::vector<int> joints;
    int inverseBindAccessor = -1;
};

size_t componentByteSize(uint32_t compType) {
    switch (compType) {
        case kCompByte:
        case kCompUByte:  return 1u;
        case kCompShort:
        case kCompUShort: return 2u;
        case kCompUInt:
        case kCompFloat:  return 4u;
        default:          return 0u;
    }
}

int typeComponentCount(const std::string& type) {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    if (type == "MAT4") return 16;
    return 0;
}

class GltfContext {
public:
    GltfContext(const JsonValue& root, const uint8_t* binPtr, size_t binSize)
        : root_(root), binPtr_(binPtr), binSize_(binSize) {}

    void parseTables() {
        if (const auto* bvs = root_.get("bufferViews"); bvs && bvs->isArray()) {
            bufferViews_.reserve(bvs->arrVal.size());
            for (const auto& j : bvs->arrVal) {
                GltfBufferView bv{};
                bv.buffer = j.getInt("buffer", 0);
                bv.byteOffset = static_cast<size_t>(std::max(0, j.getInt("byteOffset", 0)));
                bv.byteLength = static_cast<size_t>(std::max(0, j.getInt("byteLength", 0)));
                bv.byteStride = static_cast<size_t>(std::max(0, j.getInt("byteStride", 0)));
                bufferViews_.push_back(bv);
            }
        }
        if (const auto* accs = root_.get("accessors"); accs && accs->isArray()) {
            accessors_.reserve(accs->arrVal.size());
            for (const auto& j : accs->arrVal) {
                GltfAccessor a{};
                a.bufferView = j.getInt("bufferView", -1);
                a.byteOffset = static_cast<size_t>(std::max(0, j.getInt("byteOffset", 0)));
                a.componentType = static_cast<uint32_t>(std::max(0, j.getInt("componentType", 0)));
                a.normalized = j.getBool("normalized", false);
                a.count = static_cast<size_t>(std::max(0, j.getInt("count", 0)));
                a.numComponents = typeComponentCount(j.getString("type"));
                accessors_.push_back(a);
            }
        }
        parseNodes();
        parseSkins();
    }

    const GltfBufferView* bufferView(int idx) const {
        if (idx < 0 || static_cast<size_t>(idx) >= bufferViews_.size()) return nullptr;
        return &bufferViews_[static_cast<size_t>(idx)];
    }

    bool bufferViewSlice(int idx, const uint8_t*& outPtr, size_t& outLen) const {
        const GltfBufferView* bv = bufferView(idx);
        if (!bv || bv->buffer != 0 || !binPtr_) return false;
        if (bv->byteOffset > binSize_ || bv->byteLength > binSize_ - bv->byteOffset) return false;
        outPtr = binPtr_ + bv->byteOffset;
        outLen = bv->byteLength;
        return true;
    }

    bool readAccessorFloats(int accIdx, int expectedComps, std::vector<float>& out) const {
        out.clear();
        const uint8_t* base = nullptr;
        size_t stride = 0;
        const GltfAccessor* acc = resolveAccessor(accIdx, expectedComps, base, stride);
        if (!acc) return false;

        const size_t compSz = componentByteSize(acc->componentType);
        out.resize(acc->count * static_cast<size_t>(expectedComps), 0.0f);
        for (size_t i = 0; i < acc->count; ++i) {
            const uint8_t* elem = base + i * stride;
            for (int c = 0; c < expectedComps; ++c) {
                out[i * static_cast<size_t>(expectedComps) + static_cast<size_t>(c)] =
                    readCompFloat(elem + static_cast<size_t>(c) * compSz, acc->componentType, acc->normalized);
            }
        }
        return true;
    }

    bool readAccessorUints(int accIdx, int expectedComps, std::vector<uint32_t>& out) const {
        out.clear();
        const uint8_t* base = nullptr;
        size_t stride = 0;
        const GltfAccessor* acc = resolveAccessor(accIdx, expectedComps, base, stride);
        if (!acc) return false;

        const size_t compSz = componentByteSize(acc->componentType);
        out.resize(acc->count * static_cast<size_t>(expectedComps), 0u);
        for (size_t i = 0; i < acc->count; ++i) {
            const uint8_t* elem = base + i * stride;
            for (int c = 0; c < expectedComps; ++c) {
                const uint8_t* p = elem + static_cast<size_t>(c) * compSz;
                uint32_t val = 0;
                if (acc->componentType == kCompUByte) val = *p;
                else if (acc->componentType == kCompUShort) val = readU16LE(p);
                else if (acc->componentType == kCompUInt) val = readU32LE(p);
                else if (acc->componentType == kCompByte) val = static_cast<uint32_t>(std::max<int>(0, readI8(p)));
                else if (acc->componentType == kCompShort) val = static_cast<uint32_t>(std::max<int>(0, readI16LE(p)));
                else return false;
                out[i * static_cast<size_t>(expectedComps) + static_cast<size_t>(c)] = val;
            }
        }
        return true;
    }

    bool readAccessorMat4s(int accIdx, std::vector<Mat4>& out) const {
        out.clear();
        std::vector<float> flat;
        if (!readAccessorFloats(accIdx, 16, flat)) return false;
        const size_t count = flat.size() / 16u;
        out.resize(count);
        for (size_t i = 0; i < count; ++i) {
            std::memcpy(out[i].data(), flat.data() + i * 16u, sizeof(Mat4));
        }
        return true;
    }

    const std::vector<GltfNode>& nodes() const { return nodes_; }
    const std::vector<GltfSkin>& skins() const { return skins_; }

private:
    const GltfAccessor* resolveAccessor(int accIdx, int expectedComps,
                                        const uint8_t*& outBase, size_t& outStride) const {
        if (accIdx < 0 || static_cast<size_t>(accIdx) >= accessors_.size()) return nullptr;
        const GltfAccessor& acc = accessors_[static_cast<size_t>(accIdx)];
        if (acc.numComponents != expectedComps || acc.count > kMaxAccessorCount) return nullptr;
        const size_t compSz = componentByteSize(acc.componentType);
        if (compSz == 0) return nullptr;
        const uint8_t* bvPtr = nullptr;
        size_t bvLen = 0;
        if (!bufferViewSlice(acc.bufferView, bvPtr, bvLen)) return nullptr;
        const GltfBufferView* bv = bufferView(acc.bufferView);
        const size_t elemSz = compSz * static_cast<size_t>(expectedComps);
        const size_t stride = (bv->byteStride != 0) ? bv->byteStride : elemSz;
        if (stride < elemSz || acc.byteOffset > bvLen) return nullptr;
        if (acc.count > 0) {
            const size_t avail = bvLen - acc.byteOffset;
            if (elemSz > avail) return nullptr;
            if (acc.count - 1u > (avail - elemSz) / stride) return nullptr;
        }
        outBase = bvPtr + acc.byteOffset;
        outStride = stride;
        return &acc;
    }

    static float readCompFloat(const uint8_t* p, uint32_t compType, bool normalized) {
        switch (compType) {
            case kCompFloat:
                return readF32LE(p);
            case kCompUByte:
                return normalized ? static_cast<float>(*p) / 255.0f : static_cast<float>(*p);
            case kCompUShort: {
                const uint16_t v = readU16LE(p);
                return normalized ? static_cast<float>(v) / 65535.0f : static_cast<float>(v);
            }
            case kCompByte: {
                const int8_t v = readI8(p);
                return normalized ? std::max(-1.0f, static_cast<float>(v) / 127.0f) : static_cast<float>(v);
            }
            case kCompShort: {
                const int16_t v = readI16LE(p);
                return normalized ? std::max(-1.0f, static_cast<float>(v) / 32767.0f) : static_cast<float>(v);
            }
            case kCompUInt:
                return static_cast<float>(readU32LE(p));
            default:
                return 0.0f;
        }
    }

    void parseNodes() {
        const auto* jNodes = root_.get("nodes");
        if (!jNodes || !jNodes->isArray()) return;
        nodes_.resize(jNodes->arrVal.size());
        for (size_t i = 0; i < jNodes->arrVal.size(); ++i) {
            const auto& j = jNodes->arrVal[i];
            GltfNode& n = nodes_[i];
            n.name = j.getString("name");
            n.mesh = j.getInt("mesh", -1);
            n.skin = j.getInt("skin", -1);
            if (const auto* ch = j.get("children"); ch && ch->isArray()) {
                for (const auto& c : ch->arrVal) {
                    const int ci = c.asInt(-1);
                    if (ci >= 0 && static_cast<size_t>(ci) < nodes_.size()) {
                        n.children.push_back(ci);
                    }
                }
            }
            if (const auto* mat = j.get("matrix"); mat && mat->isArray() && mat->arrVal.size() == 16) {
                for (size_t k = 0; k < 16; ++k) n.localMat[k] = mat->arrVal[k].asFloat(0.0f);
                decomposeMat4ToTRS(n.localMat, n.t, n.q, n.s);
            } else {
                if (const auto* tr = j.get("translation"); tr && tr->isArray() && tr->arrVal.size() == 3) {
                    for (int k = 0; k < 3; ++k) n.t[k] = tr->arrVal[k].asFloat(0.0f);
                }
                if (const auto* rot = j.get("rotation"); rot && rot->isArray() && rot->arrVal.size() == 4) {
                    for (int k = 0; k < 4; ++k) n.q[k] = rot->arrVal[k].asFloat(k == 3 ? 1.0f : 0.0f);
                }
                if (const auto* sc = j.get("scale"); sc && sc->isArray() && sc->arrVal.size() == 3) {
                    for (int k = 0; k < 3; ++k) n.s[k] = sc->arrVal[k].asFloat(1.0f);
                }
                n.localMat = mat4FromTRS(n.t, n.q, n.s);
            }
        }
        for (size_t i = 0; i < nodes_.size(); ++i) {
            for (int c : nodes_[i].children) {
                if (nodes_[static_cast<size_t>(c)].parent == -1) {
                    nodes_[static_cast<size_t>(c)].parent = static_cast<int>(i);
                }
            }
        }
        for (size_t i = 0; i < nodes_.size(); ++i) {
            if (nodes_[i].parent == -1) propagateWorld(static_cast<int>(i), mat4Identity(), 0);
        }
    }

    void propagateWorld(int nodeIdx, const Mat4& parentWorld, size_t depth) {
        if (depth > kMaxJsonDepth || nodeIdx < 0 || static_cast<size_t>(nodeIdx) >= nodes_.size()) return;
        GltfNode& n = nodes_[static_cast<size_t>(nodeIdx)];
        n.worldMat = mat4Mul(parentWorld, n.localMat);
        for (int c : n.children) propagateWorld(c, n.worldMat, depth + 1);
    }

    void parseSkins() {
        const auto* jSkins = root_.get("skins");
        if (!jSkins || !jSkins->isArray()) return;
        skins_.reserve(jSkins->arrVal.size());
        for (const auto& j : jSkins->arrVal) {
            GltfSkin sk{};
            sk.inverseBindAccessor = j.getInt("inverseBindMatrices", -1);
            if (const auto* js = j.get("joints"); js && js->isArray()) {
                for (const auto& v : js->arrVal) {
                    sk.joints.push_back(v.asInt(-1));
                }
            }
            skins_.push_back(std::move(sk));
        }
    }

    const JsonValue& root_;
    const uint8_t* binPtr_ = nullptr;
    size_t binSize_ = 0;
    std::vector<GltfBufferView> bufferViews_;
    std::vector<GltfAccessor> accessors_;
    std::vector<GltfNode> nodes_;
    std::vector<GltfSkin> skins_;
};

// ---------- Name Matching & Humanoid Mapping ----------

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c >= 'A' && c <= 'Z') out.push_back(static_cast<char>(c - 'A' + 'a'));
        else out.push_back(static_cast<char>(c));
    }
    return out;
}

bool isAsciiAlpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool containsWord(const std::string& lower, std::string_view word) {
    size_t pos = 0;
    while ((pos = lower.find(word, pos)) != std::string::npos) {
        const bool leftOk = (pos == 0) || !isAsciiAlpha(lower[pos - 1]);
        const size_t end = pos + word.size();
        const bool rightOk = (end >= lower.size()) || !isAsciiAlpha(lower[end]);
        if (leftOk && rightOk) return true;
        pos = end;
    }
    return false;
}

bool nameMatchesBasinMetal(const std::string& rawName) {
    if (rawName.empty()) return false;
    const std::string n = toLowerAscii(rawName);
    if (n.find("basin") != std::string::npos ||
        n.find("metal") != std::string::npos ||
        n.find("iron") != std::string::npos ||
        n.find("steel") != std::string::npos ||
        n.find("chrome") != std::string::npos ||
        rawName.find("\xE7\x9B\x86") != std::string::npos) { // UTF-8 "盆"
        return true;
    }
    return containsWord(n, "pot") || containsWord(n, "pan");
}

bool containsAny(const std::string& s, std::initializer_list<const char*> needles) {
    for (const char* w : needles) {
        if (s.find(w) != std::string::npos) return true;
    }
    return false;
}

enum class BoneSide : uint8_t { None, Left, Right };

BoneSide detectBoneSide(const std::string& lower) {
    if (lower.find("left") != std::string::npos ||
        containsWord(lower, "l") ||
        containsWord(lower, "lft") ||
        lower.ends_with(".l") || lower.ends_with("_l") || lower.ends_with("-l") ||
        lower.starts_with("l_") || lower.starts_with("l.")) {
        return BoneSide::Left;
    }
    if (lower.find("right") != std::string::npos ||
        containsWord(lower, "r") ||
        containsWord(lower, "rgt") ||
        lower.ends_with(".r") || lower.ends_with("_r") || lower.ends_with("-r") ||
        lower.starts_with("r_") || lower.starts_with("r.")) {
        return BoneSide::Right;
    }
    return BoneSide::None;
}

void assignIfUnset(int& slot, int boneIdx) {
    if (slot == -1 && boneIdx >= 0) slot = boneIdx;
}

void applyCanonicalHumanBone(GlbHumanoidMap& map, const std::string& rawBoneName, int boneIdx) {
    if (boneIdx < 0) return;
    const std::string b = toLowerAscii(rawBoneName);
    if (b == "hips") assignIfUnset(map.hips, boneIdx);
    else if (b == "spine") assignIfUnset(map.spine, boneIdx);
    else if (b == "chest") assignIfUnset(map.chest, boneIdx);
    else if (b == "upperchest") assignIfUnset(map.chest, boneIdx);
    else if (b == "neck") assignIfUnset(map.neck, boneIdx);
    else if (b == "head") assignIfUnset(map.head, boneIdx);
    else if (b == "leftupperarm") assignIfUnset(map.upperArmL, boneIdx);
    else if (b == "leftlowerarm") assignIfUnset(map.lowerArmL, boneIdx);
    else if (b == "lefthand") assignIfUnset(map.handL, boneIdx);
    else if (b == "rightupperarm") assignIfUnset(map.upperArmR, boneIdx);
    else if (b == "rightlowerarm") assignIfUnset(map.lowerArmR, boneIdx);
    else if (b == "righthand") assignIfUnset(map.handR, boneIdx);
    else if (b == "leftupperleg") assignIfUnset(map.upperLegL, boneIdx);
    else if (b == "leftlowerleg") assignIfUnset(map.lowerLegL, boneIdx);
    else if (b == "leftfoot") assignIfUnset(map.footL, boneIdx);
    else if (b == "rightupperleg") assignIfUnset(map.upperLegR, boneIdx);
    else if (b == "rightlowerleg") assignIfUnset(map.lowerLegR, boneIdx);
    else if (b == "rightfoot") assignIfUnset(map.footR, boneIdx);
}

void pushUnique(std::vector<int>& vec, int idx) {
    if (std::find(vec.begin(), vec.end(), idx) == vec.end()) vec.push_back(idx);
}

void populateHumanoidFromVrm(const JsonValue& root, const std::unordered_map<int, int>& nodeToBone,
                             GlbHumanoidMap& map) {
    const JsonValue* exts = root.get("extensions");
    if (!exts || !exts->isObject()) return;

    auto boneForNode = [&](int nodeIdx) -> int {
        auto it = nodeToBone.find(nodeIdx);
        return (it != nodeToBone.end()) ? it->second : -1;
    };

    // VRM 1.0: extensions.VRMC_vrm.humanoid.humanBones.<name>.node
    if (const auto* vrm1 = exts->get("VRMC_vrm")) {
        const auto* hum = vrm1->get("humanoid");
        const auto* hb = hum ? hum->get("humanBones") : nullptr;
        if (hb && hb->isObject()) {
            for (const auto& [k, v] : hb->objVal) {
                applyCanonicalHumanBone(map, k, boneForNode(v.getInt("node", -1)));
            }
        }
    }

    // VRM 0.x: extensions.VRM.humanoid.humanBones[{ "bone": "...", "node": N }]
    if (const auto* vrm0 = exts->get("VRM")) {
        const auto* hum = vrm0->get("humanoid");
        const auto* hb = hum ? hum->get("humanBones") : nullptr;
        if (hb && hb->isArray()) {
            for (const auto& entry : hb->arrVal) {
                applyCanonicalHumanBone(map, entry.getString("bone"), boneForNode(entry.getInt("node", -1)));
            }
        }
    }
}

void populateHumanoidByHeuristics(const std::vector<GlbBone>& bones, GlbHumanoidMap& map) {
    int rootFallback = -1;
    int shoulderFallbackL = -1;
    int shoulderFallbackR = -1;
    for (size_t i = 0; i < bones.size(); ++i) {
        const int idx = static_cast<int>(i);
        const std::string n = toLowerAscii(bones[i].name);
        if (n.empty()) continue;

        if (containsAny(n, {"hair", "bangs", "ponytail", "twintail", "ahoge", "fringe"})) {
            pushUnique(map.hairBones, idx);
        } else if (containsAny(n, {"tail", "whale"})) {
            pushUnique(map.tailBones, idx);
        }
        if (containsAny(n, {"skirt", "dress", "apron", "cape"})) pushUnique(map.skirtBones, idx);

        if (containsAny(n, {"hips", "pelvis"})) assignIfUnset(map.hips, idx);
        else if (rootFallback == -1 && containsWord(n, "root")) rootFallback = idx;

        if (containsAny(n, {"upper_chest", "upperchest", "chest", "torso"})) assignIfUnset(map.chest, idx);
        else if (n.find("spine") != std::string::npos) assignIfUnset(map.spine, idx);

        if (n.find("neck") != std::string::npos) assignIfUnset(map.neck, idx);
        if (n.find("head") != std::string::npos && !containsAny(n, {"hair", "band", "phone", "wear", "top"})) {
            assignIfUnset(map.head, idx);
        }

        const BoneSide side = detectBoneSide(n);
        if (side == BoneSide::None) continue;
        const bool isLeft = (side == BoneSide::Left);

        const bool isFinger = containsAny(n, {"thumb", "index", "middle", "ring", "pinky", "little"});
        if (!isFinger && containsAny(n, {"forearm", "lowerarm", "lower_arm", "elbow"})) {
            assignIfUnset(isLeft ? map.lowerArmL : map.lowerArmR, idx);
        } else if (!isFinger && containsAny(n, {"upperarm", "upper_arm", "arm"})) {
            assignIfUnset(isLeft ? map.upperArmL : map.upperArmR, idx);
        } else if (!isFinger && n.find("shoulder") != std::string::npos) {
            assignIfUnset(isLeft ? shoulderFallbackL : shoulderFallbackR, idx);
        } else if (!isFinger && containsAny(n, {"hand", "wrist"})) {
            assignIfUnset(isLeft ? map.handL : map.handR, idx);
        } else if (containsAny(n, {"lowerleg", "lower_leg", "shin", "calf", "knee"})) {
            assignIfUnset(isLeft ? map.lowerLegL : map.lowerLegR, idx);
        } else if (containsAny(n, {"upperleg", "upper_leg", "thigh"})) {
            assignIfUnset(isLeft ? map.upperLegL : map.upperLegR, idx);
        } else if (n.find("toe") == std::string::npos && containsAny(n, {"foot", "ankle"})) {
            assignIfUnset(isLeft ? map.footL : map.footR, idx);
        }
    }
    if (map.hips == -1) map.hips = rootFallback;
    if (map.upperArmL == -1) map.upperArmL = shoulderFallbackL;
    if (map.upperArmR == -1) map.upperArmR = shoulderFallbackR;
}

// ---------- Asset Extraction ----------

void loadTextures(const JsonValue& root, const GltfContext& ctx, const PngDecodeFn& decodeFn,
                  std::vector<GlbTexture>& outTextures) {
    const auto* jTexs = root.get("textures");
    if (!jTexs || !jTexs->isArray()) return;
    const auto* jImgs = root.get("images");

    std::unordered_map<int, size_t> decodedImageIdx;
    outTextures.resize(jTexs->arrVal.size());

    for (size_t i = 0; i < jTexs->arrVal.size(); ++i) {
        const int srcIdx = jTexs->arrVal[i].getInt("source", -1);
        if (srcIdx < 0 || !jImgs || !jImgs->isArray() ||
            static_cast<size_t>(srcIdx) >= jImgs->arrVal.size() || !decodeFn) {
            continue;
        }
        auto cached = decodedImageIdx.find(srcIdx);
        if (cached != decodedImageIdx.end()) {
            outTextures[i] = outTextures[cached->second];
            continue;
        }

        const auto& img = jImgs->arrVal[static_cast<size_t>(srcIdx)];
        const int bvIdx = img.getInt("bufferView", -1);
        const uint8_t* ptr = nullptr;
        size_t len = 0;
        if (!ctx.bufferViewSlice(bvIdx, ptr, len) || len == 0) continue;

        GlbTexture tex{};
        if (decodeFn(ptr, len, tex.width, tex.height, tex.pbgra) &&
            tex.width > 0 && tex.height > 0 &&
            tex.pbgra.size() >= static_cast<size_t>(tex.width) * static_cast<size_t>(tex.height) * 4u) {
            tex.texId = gNextTexId.fetch_add(1u, std::memory_order_relaxed);
            outTextures[i] = std::move(tex);
            decodedImageIdx.emplace(srcIdx, i);
        }
    }
}

float linearToSrgb(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return (c <= 0.0031308f) ? (12.92f * c) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}

void loadMaterials(const JsonValue& root, std::vector<GlbMaterial>& outMaterials) {
    const auto* jMats = root.get("materials");
    if (!jMats || !jMats->isArray()) {
        outMaterials.push_back(GlbMaterial{});
        return;
    }
    outMaterials.reserve(jMats->arrVal.size());
    for (const auto& j : jMats->arrVal) {
        GlbMaterial mat{};
        mat.name = j.getString("name");
        mat.doubleSided = j.getBool("doubleSided", false);
        mat.alphaCutoff = j.getFloat("alphaCutoff", 0.45f);
        mat.alphaMask = (j.getString("alphaMode") == "MASK");

        float metallicFactor = 0.0f;
        if (const auto* pbr = j.get("pbrMetallicRoughness")) {
            if (const auto* bcf = pbr->get("baseColorFactor"); bcf && bcf->isArray() && bcf->arrVal.size() == 4) {
                // Convert glTF 2.0 linear baseColorFactor RGB to sRGB for our UNORM color target (0 and 1 stay exact).
                for (int k = 0; k < 3; ++k) mat.baseColor[k] = linearToSrgb(bcf->arrVal[k].asFloat(1.0f));
                mat.baseColor[3] = std::clamp(bcf->arrVal[3].asFloat(1.0f), 0.0f, 1.0f);
            }
            if (const auto* bct = pbr->get("baseColorTexture")) {
                mat.textureIndex = bct->getInt("index", -1);
            }
            // Default to 0 when omitted so toon/VRM materials without explicit PBR fields stay non-metallic.
            if (const auto* mf = pbr->get("metallicFactor"); mf && mf->isNumber()) {
                metallicFactor = std::clamp(mf->asFloat(0.0f), 0.0f, 1.0f);
            }
        }
        mat.metallicHint = std::max(metallicFactor, nameMatchesBasinMetal(mat.name) ? 0.78f : 0.0f);
        outMaterials.push_back(std::move(mat));
    }
    if (outMaterials.empty()) outMaterials.push_back(GlbMaterial{});
}

void computeSmoothNormals(std::vector<gpu::GpuVertex3D>& verts, const std::vector<uint32_t>& indices) {
    for (auto& v : verts) {
        v.nx = 0.0f; v.ny = 0.0f; v.nz = 0.0f;
    }
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        auto& a = verts[indices[i]];
        auto& b = verts[indices[i + 1]];
        auto& c = verts[indices[i + 2]];
        const float e1x = b.px - a.px, e1y = b.py - a.py, e1z = b.pz - a.pz;
        const float e2x = c.px - a.px, e2y = c.py - a.py, e2z = c.pz - a.pz;
        const float nx = e1y * e2z - e1z * e2y;
        const float ny = e1z * e2x - e1x * e2z;
        const float nz = e1x * e2y - e1y * e2x;
        a.nx += nx; a.ny += ny; a.nz += nz;
        b.nx += nx; b.ny += ny; b.nz += nz;
        c.nx += nx; c.ny += ny; c.nz += nz;
    }
    for (auto& v : verts) {
        const float len = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
        if (len > 1e-8f) {
            v.nx /= len; v.ny /= len; v.nz /= len;
        } else {
            v.nx = 0.0f; v.ny = 1.0f; v.nz = 0.0f;
        }
    }
}

void buildSkeleton(const GltfContext& ctx, GlbModel& model, std::unordered_map<int, int>& nodeToBone) {
    const auto& nodes = ctx.nodes();
    const auto& skins = ctx.skins();
    int primarySkin = -1;
    for (const auto& n : nodes) {
        if (n.mesh >= 0 && n.skin >= 0 && static_cast<size_t>(n.skin) < skins.size()) {
            primarySkin = n.skin;
            break;
        }
    }
    if (primarySkin < 0 && !skins.empty()) primarySkin = 0;

    if (primarySkin < 0 || skins[static_cast<size_t>(primarySkin)].joints.empty()) {
        model.hasSkin = false;
        GlbBone root{};
        root.name = "root";
        model.bones.push_back(std::move(root));
        return;
    }

    const GltfSkin& sk = skins[static_cast<size_t>(primarySkin)];
    std::vector<Mat4> invBinds;
    if (sk.inverseBindAccessor >= 0) ctx.readAccessorMat4s(sk.inverseBindAccessor, invBinds);

    model.hasSkin = true;
    const size_t jointCount = std::min<size_t>(sk.joints.size(), kMaxSkinJoints);
    model.bones.reserve(jointCount);
    for (size_t i = 0; i < jointCount; ++i) {
        const int nodeIdx = sk.joints[i];
        GlbBone b{};
        b.nodeIndex = nodeIdx;
        if (i < invBinds.size()) b.inverseBind = invBinds[i];
        if (nodeIdx >= 0 && static_cast<size_t>(nodeIdx) < nodes.size()) {
            const GltfNode& n = nodes[static_cast<size_t>(nodeIdx)];
            b.name = n.name;
            std::memcpy(b.restTranslation, n.t, sizeof(b.restTranslation));
            std::memcpy(b.restRotation, n.q, sizeof(b.restRotation));
            std::memcpy(b.restScale, n.s, sizeof(b.restScale));
            nodeToBone.emplace(nodeIdx, static_cast<int>(i));
        }
        model.bones.push_back(std::move(b));
    }

    for (auto& b : model.bones) {
        int cur = (b.nodeIndex >= 0 && static_cast<size_t>(b.nodeIndex) < nodes.size())
                      ? nodes[static_cast<size_t>(b.nodeIndex)].parent
                      : -1;
        while (cur >= 0 && static_cast<size_t>(cur) < nodes.size()) {
            auto it = nodeToBone.find(cur);
            if (it != nodeToBone.end()) {
                b.parentIndex = it->second;
                break;
            }
            cur = nodes[static_cast<size_t>(cur)].parent;
        }
        // Preserve non-joint Armature container transforms on root bones.
        if (b.parentIndex == -1 && b.nodeIndex >= 0 &&
            static_cast<size_t>(b.nodeIndex) < nodes.size() &&
            nodes[static_cast<size_t>(b.nodeIndex)].parent >= 0) {
            decomposeMat4ToTRS(nodes[static_cast<size_t>(b.nodeIndex)].worldMat,
                               b.restTranslation, b.restRotation, b.restScale);
        }
    }
}

void buildJointRemapForSkin(const GltfContext& ctx, int skinIdx,
                            const std::unordered_map<int, int>& nodeToBone,
                            std::vector<uint8_t>& outRemap) {
    outRemap.clear();
    const auto& skins = ctx.skins();
    if (skinIdx < 0 || static_cast<size_t>(skinIdx) >= skins.size()) return;
    const auto& joints = skins[static_cast<size_t>(skinIdx)].joints;
    outRemap.reserve(joints.size());
    for (int nodeIdx : joints) {
        auto it = nodeToBone.find(nodeIdx);
        const int boneIdx = (it != nodeToBone.end()) ? std::clamp(it->second, 0, 63) : 0;
        outRemap.push_back(static_cast<uint8_t>(boneIdx));
    }
}

void extractPrimitive(const JsonValue& prim, const GltfContext& ctx, const GltfNode& node,
                      const std::unordered_map<int, int>& nodeToBone, GlbModel& model) {
    const int mode = prim.getInt("mode", 4); // 4 = TRIANGLES
    if (mode != 4) return;
    const auto* attrs = prim.get("attributes");
    if (!attrs || !attrs->isObject()) return;

    std::vector<float> pos, norm, uv, weights;
    std::vector<uint32_t> joints, indices;
    if (!ctx.readAccessorFloats(attrs->getInt("POSITION", -1), 3, pos) || pos.empty()) return;

    const size_t vertCount = pos.size() / 3u;
    const bool hasNorm = ctx.readAccessorFloats(attrs->getInt("NORMAL", -1), 3, norm) &&
                         (norm.size() == vertCount * 3u);
    const bool hasUv = ctx.readAccessorFloats(attrs->getInt("TEXCOORD_0", -1), 2, uv) &&
                       (uv.size() == vertCount * 2u);

    const int jointsAcc = attrs->getInt("JOINTS_0", -1);
    const int weightsAcc = attrs->getInt("WEIGHTS_0", -1);
    std::vector<uint8_t> jointRemap;
    const bool hasSkinData = (node.skin >= 0) &&
                             ctx.readAccessorUints(jointsAcc, 4, joints) &&
                             ctx.readAccessorFloats(weightsAcc, 4, weights) &&
                             joints.size() == vertCount * 4u &&
                             weights.size() == vertCount * 4u;
    if (hasSkinData) buildJointRemapForSkin(ctx, node.skin, nodeToBone, jointRemap);

    const int idxAcc = prim.getInt("indices", -1);
    if (idxAcc >= 0) {
        if (!ctx.readAccessorUints(idxAcc, 1, indices)) return;
        for (uint32_t idx : indices) {
            if (idx >= vertCount) return;
        }
    } else {
        indices.resize(vertCount);
        for (size_t i = 0; i < vertCount; ++i) indices[i] = static_cast<uint32_t>(i);
    }
    indices.resize(indices.size() - (indices.size() % 3u));
    if (indices.empty()) return;

    float normalMat[9]{};
    if (!hasSkinData) computeNormalMatrix3x3(node.worldMat, normalMat);

    GlbSubmesh sm{};
    sm.meshId = gNextMeshId.fetch_add(1u, std::memory_order_relaxed);
    const int rawMat = prim.getInt("material", 0);
    sm.materialIndex = (rawMat >= 0 && static_cast<size_t>(rawMat) < model.materials.size()) ? rawMat : 0;
    sm.indices = std::move(indices);
    sm.vertices.resize(vertCount);

    for (size_t i = 0; i < vertCount; ++i) {
        gpu::GpuVertex3D& v = sm.vertices[i];
        v.px = pos[i * 3u];
        v.py = pos[i * 3u + 1u];
        v.pz = pos[i * 3u + 2u];
        if (hasNorm) {
            v.nx = norm[i * 3u];
            v.ny = norm[i * 3u + 1u];
            v.nz = norm[i * 3u + 2u];
        }
        if (hasUv) {
            v.u = uv[i * 2u];
            v.v = uv[i * 2u + 1u];
        }

        if (hasSkinData) {
            float wSum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                const uint32_t rawJ = joints[i * 4u + static_cast<size_t>(k)];
                const uint8_t mapped = (rawJ < jointRemap.size())
                                           ? jointRemap[rawJ]
                                           : static_cast<uint8_t>(std::min<uint32_t>(rawJ, kMaxSkinJoints - 1u));
                v.j[k] = static_cast<uint8_t>(std::min<size_t>(mapped, std::min<size_t>(model.bones.size(), kMaxSkinJoints) - 1u));
                v.w[k] = std::max(0.0f, weights[i * 4u + static_cast<size_t>(k)]);
                wSum += v.w[k];
            }
            if (wSum > 1e-6f) {
                const float inv = 1.0f / wSum;
                for (int k = 0; k < 4; ++k) v.w[k] *= inv;
            } else {
                v.j[0] = 0; v.j[1] = 0; v.j[2] = 0; v.j[3] = 0;
                v.w[0] = 1.0f; v.w[1] = 0.0f; v.w[2] = 0.0f; v.w[3] = 0.0f;
            }
        } else {
            transformPoint(node.worldMat, v.px, v.py, v.pz);
            if (hasNorm) transformNormal(normalMat, v.nx, v.ny, v.nz);
            v.j[0] = 0; v.j[1] = 0; v.j[2] = 0; v.j[3] = 0;
            v.w[0] = 1.0f; v.w[1] = 0.0f; v.w[2] = 0.0f; v.w[3] = 0.0f;
        }
    }

    if (!hasNorm) computeSmoothNormals(sm.vertices, sm.indices);
    model.submeshes.push_back(std::move(sm));
}

void collectMeshNodes(const JsonValue& root, const GltfContext& ctx, std::vector<int>& outNodes) {
    const auto& nodes = ctx.nodes();
    std::vector<bool> visited(nodes.size(), false);
    auto visit = [&](auto&& self, int idx, size_t depth) -> void {
        if (depth > kMaxJsonDepth || idx < 0 || static_cast<size_t>(idx) >= nodes.size()) return;
        if (visited[static_cast<size_t>(idx)]) return;
        visited[static_cast<size_t>(idx)] = true;
        const auto& n = nodes[static_cast<size_t>(idx)];
        if (n.mesh >= 0) outNodes.push_back(idx);
        for (int c : n.children) self(self, c, depth + 1);
    };

    const auto* scenes = root.get("scenes");
    const int sceneIdx = root.getInt("scene", 0);
    if (scenes && scenes->isArray() && sceneIdx >= 0 && static_cast<size_t>(sceneIdx) < scenes->arrVal.size()) {
        const auto* sn = scenes->arrVal[static_cast<size_t>(sceneIdx)].get("nodes");
        if (sn && sn->isArray()) {
            for (const auto& v : sn->arrVal) visit(visit, v.asInt(-1), 0);
            return;
        }
    }
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].mesh >= 0) outNodes.push_back(static_cast<int>(i));
    }
}

void computeBoundsAndNormalization(GlbModel& model) {
    bool hasAny = false;
    float bmin[3]{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    float bmax[3]{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
    for (const auto& sm : model.submeshes) {
        for (const auto& v : sm.vertices) {
            hasAny = true;
            bmin[0] = std::min(bmin[0], v.px); bmax[0] = std::max(bmax[0], v.px);
            bmin[1] = std::min(bmin[1], v.py); bmax[1] = std::max(bmax[1], v.py);
            bmin[2] = std::min(bmin[2], v.pz); bmax[2] = std::max(bmax[2], v.pz);
        }
    }
    if (!hasAny) return;
    std::memcpy(model.boundsMin, bmin, sizeof(bmin));
    std::memcpy(model.boundsMax, bmax, sizeof(bmax));
    const float height = bmax[1] - bmin[1];
    model.scaleNorm = (height > 1e-5f) ? (1.0f / height) : 1.0f;
    model.groundOffsetY = -bmin[1];
    model.centerOffsetX = -0.5f * (bmin[0] + bmax[0]);
    model.centerOffsetZ = -0.5f * (bmin[2] + bmax[2]);
}

// ---------- Procedural Test GLB Builder ----------

void appendBoxPart(std::vector<float>& pos, std::vector<float>& norm, std::vector<float>& uv,
                   std::vector<uint8_t>& joints, std::vector<float>& weights, std::vector<uint16_t>& indices,
                   float hx, float y0, float y1, float hz, uint8_t boneIdx) {
    struct Face { float n[3]; float p[4][3]; };
    const Face faces[6] = {
        {{ 0,  0,  1}, {{-hx, y0,  hz}, { hx, y0,  hz}, { hx, y1,  hz}, {-hx, y1,  hz}}},
        {{ 0,  0, -1}, {{ hx, y0, -hz}, {-hx, y0, -hz}, {-hx, y1, -hz}, { hx, y1, -hz}}},
        {{ 1,  0,  0}, {{ hx, y0,  hz}, { hx, y0, -hz}, { hx, y1, -hz}, { hx, y1,  hz}}},
        {{-1,  0,  0}, {{-hx, y0, -hz}, {-hx, y0,  hz}, {-hx, y1,  hz}, {-hx, y1, -hz}}},
        {{ 0,  1,  0}, {{-hx, y1,  hz}, { hx, y1,  hz}, { hx, y1, -hz}, {-hx, y1, -hz}}},
        {{ 0, -1,  0}, {{-hx, y0, -hz}, { hx, y0, -hz}, { hx, y0,  hz}, {-hx, y0,  hz}}}
    };
    const float uvs[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    for (const auto& f : faces) {
        const uint16_t base = static_cast<uint16_t>(pos.size() / 3u);
        for (int k = 0; k < 4; ++k) {
            pos.insert(pos.end(), {f.p[k][0], f.p[k][1], f.p[k][2]});
            norm.insert(norm.end(), {f.n[0], f.n[1], f.n[2]});
            uv.insert(uv.end(), {uvs[k][0], uvs[k][1]});
            joints.insert(joints.end(), {boneIdx, 0, 0, 0});
            weights.insert(weights.end(), {1.0f, 0.0f, 0.0f, 0.0f});
        }
        indices.insert(indices.end(), {base, static_cast<uint16_t>(base + 1), static_cast<uint16_t>(base + 2),
                                       base, static_cast<uint16_t>(base + 2), static_cast<uint16_t>(base + 3)});
    }
}

void padBuffer4(std::vector<uint8_t>& buf, uint8_t padByte) {
    while ((buf.size() & 3u) != 0u) buf.push_back(padByte);
}

} // namespace

bool loadGlbFromMemory(const uint8_t* data, size_t size, const PngDecodeFn& decodeFn,
                       GlbModel& outModel, std::string* outError) {
    outModel = GlbModel{};
    if (!data || size < 12u) {
        setErr(outError, "GLB buffer too small");
        return false;
    }
    const uint32_t magic = readU32LE(data);
    const uint32_t version = readU32LE(data + 4);
    const uint32_t totalLen = readU32LE(data + 8);
    if (magic != kGlbMagic) {
        setErr(outError, "Invalid GLB magic");
        return false;
    }
    if (version != kGlbVersion) {
        setErr(outError, "Unsupported GLB version");
        return false;
    }
    if (totalLen < 12u || totalLen > size) {
        setErr(outError, "Truncated GLB payload");
        return false;
    }

    const uint8_t* jsonPtr = nullptr;
    size_t jsonLen = 0;
    const uint8_t* binPtr = nullptr;
    size_t binLen = 0;

    size_t off = 12u;
    while (off + 8u <= totalLen) {
        const uint32_t chunkLen = readU32LE(data + off);
        const uint32_t chunkType = readU32LE(data + off + 4);
        off += 8u;
        if (chunkLen > totalLen - off) {
            setErr(outError, "Truncated GLB chunk");
            return false;
        }
        if (chunkType == kChunkTypeJson && !jsonPtr) {
            jsonPtr = data + off;
            jsonLen = chunkLen;
        } else if (chunkType == kChunkTypeBin && !binPtr) {
            binPtr = data + off;
            binLen = chunkLen;
        }
        off += chunkLen;
    }
    if (!jsonPtr || jsonLen == 0) {
        setErr(outError, "Missing GLB JSON chunk");
        return false;
    }

    JsonValue root;
    JsonParser parser(reinterpret_cast<const char*>(jsonPtr), jsonLen);
    if (!parser.parse(root, outError)) return false;
    if (!root.isObject()) {
        setErr(outError, "glTF root must be an object");
        return false;
    }

    GltfContext ctx(root, binPtr, binLen);
    ctx.parseTables();

    if (const auto* scenes = root.get("scenes"); scenes && scenes->isArray()) {
        const int sIdx = root.getInt("scene", 0);
        if (sIdx >= 0 && static_cast<size_t>(sIdx) < scenes->arrVal.size()) {
            outModel.name = scenes->arrVal[static_cast<size_t>(sIdx)].getString("name");
        }
    }

    loadTextures(root, ctx, decodeFn, outModel.textures);
    loadMaterials(root, outModel.materials);

    std::unordered_map<int, int> nodeToBone;
    buildSkeleton(ctx, outModel, nodeToBone);
    populateHumanoidFromVrm(root, nodeToBone, outModel.humanoid);
    populateHumanoidByHeuristics(outModel.bones, outModel.humanoid);

    const auto* jMeshes = root.get("meshes");
    std::vector<int> meshNodes;
    collectMeshNodes(root, ctx, meshNodes);
    if (jMeshes && jMeshes->isArray()) {
        for (int nodeIdx : meshNodes) {
            const GltfNode& node = ctx.nodes()[static_cast<size_t>(nodeIdx)];
            if (node.mesh < 0 || static_cast<size_t>(node.mesh) >= jMeshes->arrVal.size()) continue;
            const auto& meshObj = jMeshes->arrVal[static_cast<size_t>(node.mesh)];
            const auto* prims = meshObj.get("primitives");
            if (!prims || !prims->isArray()) continue;
            for (const auto& prim : prims->arrVal) {
                extractPrimitive(prim, ctx, node, nodeToBone, outModel);
            }
        }
    }

    if (outModel.submeshes.empty()) {
        setErr(outError, "GLB contains no valid triangle primitives");
        return false;
    }
    computeBoundsAndNormalization(outModel);
    return true;
}

bool loadGlbFromFile(const std::filesystem::path& path, const PngDecodeFn& decodeFn,
                     GlbModel& outModel, std::string* outError) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        setErr(outError, "Failed to open GLB file");
        return false;
    }
    const std::streamoff fileSize = ifs.tellg();
    if (fileSize <= 0) {
        setErr(outError, "GLB file is empty");
        return false;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(fileSize));
    ifs.seekg(0, std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(bytes.data()), fileSize)) {
        setErr(outError, "Failed to read GLB file");
        return false;
    }
    return loadGlbFromMemory(bytes.data(), bytes.size(), decodeFn, outModel, outError);
}

bool buildProceduralTestGlb(std::vector<uint8_t>& outGlb) {
    outGlb.clear();
    std::vector<float> pos, norm, uv, weights;
    std::vector<uint8_t> joints;
    std::vector<uint16_t> indices;

    appendBoxPart(pos, norm, uv, joints, weights, indices, 0.20f, 0.0f, 0.50f, 0.15f, 0);
    appendBoxPart(pos, norm, uv, joints, weights, indices, 0.18f, 0.50f, 1.0f, 0.15f, 1);

    const uint32_t vertCount = static_cast<uint32_t>(pos.size() / 3u);
    const uint32_t indexCount = static_cast<uint32_t>(indices.size());

    std::vector<uint8_t> bin;
    const size_t posOff = bin.size();
    for (float v : pos) appendF32LE(bin, v);
    const size_t posLen = bin.size() - posOff;

    const size_t normOff = bin.size();
    for (float v : norm) appendF32LE(bin, v);
    const size_t normLen = bin.size() - normOff;

    const size_t uvOff = bin.size();
    for (float v : uv) appendF32LE(bin, v);
    const size_t uvLen = bin.size() - uvOff;

    const size_t jntOff = bin.size();
    bin.insert(bin.end(), joints.begin(), joints.end());
    padBuffer4(bin, 0);
    const size_t jntLen = joints.size();

    const size_t wgtOff = bin.size();
    for (float v : weights) appendF32LE(bin, v);
    const size_t wgtLen = bin.size() - wgtOff;

    const size_t idxOff = bin.size();
    for (uint16_t v : indices) appendU16LE(bin, v);
    padBuffer4(bin, 0);
    const size_t idxLen = indices.size() * sizeof(uint16_t);

    const size_t ibmOff = bin.size();
    const Mat4 ibm0 = mat4Identity();
    Mat4 ibm1 = mat4Identity();
    ibm1[13] = -0.5f;
    for (float v : ibm0) appendF32LE(bin, v);
    for (float v : ibm1) appendF32LE(bin, v);
    const size_t ibmLen = 2u * 16u * sizeof(float);

    std::string json =
        "{\"asset\":{\"version\":\"2.0\",\"generator\":\"AnimatedCursor\"},"
        "\"scene\":0,\"scenes\":[{\"name\":\"ProceduralTest\",\"nodes\":[0,2]}],"
        "\"nodes\":["
        "{\"name\":\"hips\",\"children\":[1],\"translation\":[0,0,0]},"
        "{\"name\":\"head\",\"translation\":[0,0.5,0]},"
        "{\"name\":\"character\",\"mesh\":0,\"skin\":0}"
        "],"
        "\"skins\":[{\"joints\":[0,1],\"inverseBindMatrices\":6}],"
        "\"materials\":[{\"name\":\"TestBody\",\"pbrMetallicRoughness\":"
        "{\"baseColorFactor\":[0.95,0.65,0.72,1.0],\"metallicFactor\":0.0}}],"
        "\"meshes\":[{\"primitives\":[{\"material\":0,\"indices\":5,\"attributes\":"
        "{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2,\"JOINTS_0\":3,\"WEIGHTS_0\":4}}]}],"
        "\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) + "}],"
        "\"bufferViews\":["
        "{\"buffer\":0,\"byteOffset\":" + std::to_string(posOff) + ",\"byteLength\":" + std::to_string(posLen) + "},"
        "{\"buffer\":0,\"byteOffset\":" + std::to_string(normOff) + ",\"byteLength\":" + std::to_string(normLen) + "},"
        "{\"buffer\":0,\"byteOffset\":" + std::to_string(uvOff) + ",\"byteLength\":" + std::to_string(uvLen) + "},"
        "{\"buffer\":0,\"byteOffset\":" + std::to_string(jntOff) + ",\"byteLength\":" + std::to_string(jntLen) + "},"
        "{\"buffer\":0,\"byteOffset\":" + std::to_string(wgtOff) + ",\"byteLength\":" + std::to_string(wgtLen) + "},"
        "{\"buffer\":0,\"byteOffset\":" + std::to_string(idxOff) + ",\"byteLength\":" + std::to_string(idxLen) + "},"
        "{\"buffer\":0,\"byteOffset\":" + std::to_string(ibmOff) + ",\"byteLength\":" + std::to_string(ibmLen) + "}"
        "],"
        "\"accessors\":["
        "{\"bufferView\":0,\"componentType\":5126,\"count\":" + std::to_string(vertCount) + ",\"type\":\"VEC3\",\"min\":[-0.2,0,-0.15],\"max\":[0.2,1,0.15]},"
        "{\"bufferView\":1,\"componentType\":5126,\"count\":" + std::to_string(vertCount) + ",\"type\":\"VEC3\"},"
        "{\"bufferView\":2,\"componentType\":5126,\"count\":" + std::to_string(vertCount) + ",\"type\":\"VEC2\"},"
        "{\"bufferView\":3,\"componentType\":5121,\"count\":" + std::to_string(vertCount) + ",\"type\":\"VEC4\"},"
        "{\"bufferView\":4,\"componentType\":5126,\"count\":" + std::to_string(vertCount) + ",\"type\":\"VEC4\"},"
        "{\"bufferView\":5,\"componentType\":5123,\"count\":" + std::to_string(indexCount) + ",\"type\":\"SCALAR\"},"
        "{\"bufferView\":6,\"componentType\":5126,\"count\":2,\"type\":\"MAT4\"}"
        "]}";

    std::vector<uint8_t> jsonChunk(json.begin(), json.end());
    padBuffer4(jsonChunk, 0x20u);

    const uint32_t totalLen = static_cast<uint32_t>(12u + 8u + jsonChunk.size() + 8u + bin.size());
    outGlb.reserve(totalLen);
    appendU32LE(outGlb, kGlbMagic);
    appendU32LE(outGlb, kGlbVersion);
    appendU32LE(outGlb, totalLen);

    appendU32LE(outGlb, static_cast<uint32_t>(jsonChunk.size()));
    appendU32LE(outGlb, kChunkTypeJson);
    outGlb.insert(outGlb.end(), jsonChunk.begin(), jsonChunk.end());

    appendU32LE(outGlb, static_cast<uint32_t>(bin.size()));
    appendU32LE(outGlb, kChunkTypeBin);
    outGlb.insert(outGlb.end(), bin.begin(), bin.end());
    return true;
}

} // namespace ac
