#pragma once

#if defined(_WIN32) || defined(_WIN64)
    #define STRATA_PLATFORM_WINDOWS 1
    #define STRATA_PLATFORM_LINUX   0
    #define STRATA_PLATFORM_MACOS   0
#elif defined(__linux__)
    #define STRATA_PLATFORM_WINDOWS 0
    #define STRATA_PLATFORM_LINUX   1
    #define STRATA_PLATFORM_MACOS   0
#elif defined(__APPLE__)
    #define STRATA_PLATFORM_WINDOWS 0
    #define STRATA_PLATFORM_LINUX   0
    #define STRATA_PLATFORM_MACOS   1
#else
    #error "Unsupported platform"
#endif

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

#if STRATA_PLATFORM_WINDOWS
    #include <malloc.h>
#endif

using i8  = int8_t;
using i16 = int16_t;
using i32 = int32_t;
using i64 = int64_t;

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;

using f32 = float;
using f64 = double;

using cstr = const char*;
using str  = std::string;

namespace StrataEngine {

struct ResourceHandle {
    static constexpr u32 INVALID_ID = 0xFFFFFFFFu;

    u32 id = INVALID_ID;
    u32 generation = 0;

    constexpr bool Valid() const noexcept { return id != INVALID_ID && generation != 0; }
    constexpr bool operator==(const ResourceHandle& other) const noexcept {
        return id == other.id && generation == other.generation;
    }
    constexpr bool operator!=(const ResourceHandle& other) const noexcept {
        return !(*this == other);
    }
};

struct Vec2 {
    f32 x = 0.0f;
    f32 y = 0.0f;

    constexpr Vec2() = default;
    constexpr Vec2(f32 x_, f32 y_) : x(x_), y(y_) {}

    Vec2 operator+(const Vec2& other) const { return Vec2(x + other.x, y + other.y); }
    Vec2 operator-(const Vec2& other) const { return Vec2(x - other.x, y - other.y); }
    Vec2 operator*(f32 scalar) const { return Vec2(x * scalar, y * scalar); }
    Vec2 operator/(f32 scalar) const { return Vec2(x / scalar, y / scalar); }

    Vec2& operator+=(const Vec2& other) { x += other.x; y += other.y; return *this; }
    Vec2& operator-=(const Vec2& other) { x -= other.x; y -= other.y; return *this; }
    Vec2& operator*=(f32 scalar) { x *= scalar; y *= scalar; return *this; }
    Vec2& operator/=(f32 scalar) { x /= scalar; y /= scalar; return *this; }

    f32 Length() const { return std::sqrt(x * x + y * y); }
    f32 LengthSq() const { return x * x + y * y; }

    Vec2 Normalized() const {
        f32 len = Length();
        return len > 0.0f ? Vec2(x / len, y / len) : Vec2();
    }

    f32 Dot(const Vec2& other) const { return x * other.x + y * other.y; }

    static constexpr Vec2 Zero() { return Vec2(0.0f, 0.0f); }
    static constexpr Vec2 One()  { return Vec2(1.0f, 1.0f); }
};

struct Vec3 {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(f32 x_, f32 y_, f32 z_) : x(x_), y(y_), z(z_) {}

    Vec3 operator+(const Vec3& other) const { return Vec3(x + other.x, y + other.y, z + other.z); }
    Vec3 operator-(const Vec3& other) const { return Vec3(x - other.x, y - other.y, z - other.z); }
    Vec3 operator-() const { return Vec3(-x, -y, -z); }
    Vec3 operator*(f32 scalar) const { return Vec3(x * scalar, y * scalar, z * scalar); }
    Vec3 operator/(f32 scalar) const { return Vec3(x / scalar, y / scalar, z / scalar); }

    Vec3& operator+=(const Vec3& other) { x += other.x; y += other.y; z += other.z; return *this; }
    Vec3& operator-=(const Vec3& other) { x -= other.x; y -= other.y; z -= other.z; return *this; }
    Vec3& operator*=(f32 scalar) { x *= scalar; y *= scalar; z *= scalar; return *this; }
    Vec3& operator/=(f32 scalar) { x /= scalar; y /= scalar; z /= scalar; return *this; }

    f32 Length() const { return std::sqrt(x * x + y * y + z * z); }
    f32 LengthSq() const { return x * x + y * y + z * z; }

    Vec3 Normalized() const {
        f32 len = Length();
        return len > 0.0f ? Vec3(x / len, y / len, z / len) : Vec3();
    }

    f32 Dot(const Vec3& other) const { return x * other.x + y * other.y + z * other.z; }
    Vec3 Cross(const Vec3& other) const {
        return Vec3(
            y * other.z - z * other.y,
            z * other.x - x * other.z,
            x * other.y - y * other.x
        );
    }

    static constexpr Vec3 Zero()    { return Vec3(0.0f, 0.0f, 0.0f); }
    static constexpr Vec3 One()     { return Vec3(1.0f, 1.0f, 1.0f); }
    static constexpr Vec3 Up()      { return Vec3(0.0f, 1.0f, 0.0f); }
    static constexpr Vec3 Forward() { return Vec3(0.0f, 0.0f, -1.0f); }
    static constexpr Vec3 Right()   { return Vec3(1.0f, 0.0f, 0.0f); }
};

struct Vec4 {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 z = 0.0f;
    f32 w = 0.0f;

    constexpr Vec4() = default;
    constexpr Vec4(f32 x_, f32 y_, f32 z_, f32 w_) : x(x_), y(y_), z(z_), w(w_) {}
    constexpr Vec4(const Vec3& v, f32 w_) : x(v.x), y(v.y), z(v.z), w(w_) {}

    Vec4 operator+(const Vec4& other) const { return Vec4(x + other.x, y + other.y, z + other.z, w + other.w); }
    Vec4 operator-(const Vec4& other) const { return Vec4(x - other.x, y - other.y, z - other.z, w - other.w); }
    Vec4 operator*(f32 scalar) const { return Vec4(x * scalar, y * scalar, z * scalar, w * scalar); }

    f32 Dot(const Vec4& other) const { return x * other.x + y * other.y + z * other.z + w * other.w; }
};

struct Mat4 {
    f32 m[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };

    constexpr Mat4() = default;
    static Mat4 Identity() { return Mat4(); }

    static Mat4 Translation(const Vec3& v) {
        Mat4 result;
        result.m[12] = v.x; result.m[13] = v.y; result.m[14] = v.z;
        return result;
    }

    static Mat4 Scale(const Vec3& v) {
        Mat4 result;
        result.m[0] = v.x; result.m[5] = v.y; result.m[10] = v.z;
        return result;
    }

    static Mat4 RotationX(f32 angle) {
        Mat4 result;
        f32 c = std::cos(angle), s = std::sin(angle);
        result.m[5] = c; result.m[6] = s; result.m[9] = -s; result.m[10] = c;
        return result;
    }

    static Mat4 RotationY(f32 angle) {
        Mat4 result;
        f32 c = std::cos(angle), s = std::sin(angle);
        result.m[0] = c; result.m[2] = -s; result.m[8] = s; result.m[10] = c;
        return result;
    }

    static Mat4 RotationZ(f32 angle) {
        Mat4 result;
        f32 c = std::cos(angle), s = std::sin(angle);
        result.m[0] = c; result.m[1] = s; result.m[4] = -s; result.m[5] = c;
        return result;
    }

    static Mat4 RotationEuler(const Vec3& angles) {
        return RotationZ(angles.z) * RotationY(angles.y) * RotationX(angles.x);
    }

    static Mat4 Perspective(f32 fovRadians, f32 aspect, f32 nearPlane, f32 farPlane) {
        Mat4 result;
        f32 tanHalfFov = std::tan(fovRadians * 0.5f);
        result.m[0]  = 1.0f / (aspect * tanHalfFov);
        result.m[5]  = 1.0f / tanHalfFov;
        result.m[10] = farPlane / (nearPlane - farPlane);
        result.m[11] = -1.0f;
        result.m[14] = (nearPlane * farPlane) / (nearPlane - farPlane);
        result.m[15] = 0.0f;
        return result;
    }

    // Proyección Reversed-Z (RH, DX12): Near -> 1.0, Far -> 0.0
    static Mat4 PerspectiveReversedZ(f32 fovRadians, f32 aspect, f32 nearPlane, f32 farPlane) {
        Mat4 result;
        f32 tanHalfFov = std::tan(fovRadians * 0.5f);
        result.m[0]  = 1.0f / (aspect * tanHalfFov);
        result.m[5]  = 1.0f / tanHalfFov;
        result.m[10] = nearPlane / (farPlane - nearPlane);
        result.m[11] = -1.0f;
        result.m[14] = (nearPlane * farPlane) / (farPlane - nearPlane);
        result.m[15] = 0.0f;
        return result;
    }

    static Mat4 LookAt(const Vec3& eye, const Vec3& target, const Vec3& up) {
        Vec3 f = (target - eye).Normalized();
        Vec3 r = f.Cross(up).Normalized();
        Vec3 u = r.Cross(f);

        Mat4 result;
        result.m[0] = r.x; result.m[1] = u.x; result.m[2]  = -f.x;
        result.m[4] = r.y; result.m[5] = u.y; result.m[6]  = -f.y;
        result.m[8] = r.z; result.m[9] = u.z; result.m[10] = -f.z;
        result.m[12] = -r.Dot(eye);
        result.m[13] = -u.Dot(eye);
        result.m[14] =  f.Dot(eye);
        return result;
    }

    Mat4 operator*(const Mat4& other) const {
        Mat4 result;
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                result.m[col * 4 + row] =
                    m[0 * 4 + row] * other.m[col * 4 + 0] +
                    m[1 * 4 + row] * other.m[col * 4 + 1] +
                    m[2 * 4 + row] * other.m[col * 4 + 2] +
                    m[3 * 4 + row] * other.m[col * 4 + 3];
            }
        }
        return result;
    }
};

struct Quat {
    f32 x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;

    constexpr Quat() = default;
    constexpr Quat(f32 x_, f32 y_, f32 z_, f32 w_) : x(x_), y(y_), z(z_), w(w_) {}

    Quat Normalized() const {
        f32 len = std::sqrt(x * x + y * y + z * z + w * w);
        return len > 0.0f ? Quat(x / len, y / len, z / len, w / len) : Quat();
    }

    static Quat FromAxisAngle(const Vec3& axis, f32 angle) {
        f32 halfAngle = angle * 0.5f;
        f32 s = std::sin(halfAngle);
        Vec3 n = axis.Normalized();
        return Quat(n.x * s, n.y * s, n.z * s, std::cos(halfAngle));
    }

    Mat4 ToMat4() const {
        Mat4 result;
        f32 xx = x * x, yy = y * y, zz = z * z;
        f32 xy = x * y, xz = x * z, yz = y * z;
        f32 wx = w * x, wy = w * y, wz = w * z;

        result.m[0] = 1.0f - 2.0f * (yy + zz);
        result.m[1] = 2.0f * (xy + wz);
        result.m[2] = 2.0f * (xz - wy);
        result.m[4] = 2.0f * (xy - wz);
        result.m[5] = 1.0f - 2.0f * (xx + zz);
        result.m[6] = 2.0f * (yz + wx);
        result.m[8] = 2.0f * (xz + wy);
        result.m[9] = 2.0f * (yz - wx);
        result.m[10] = 1.0f - 2.0f * (xx + yy);
        return result;
    }

    static constexpr Quat Identity() { return Quat(0.0f, 0.0f, 0.0f, 1.0f); }
};

struct Color {
    f32 r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;
    constexpr Color() = default;
    constexpr Color(f32 r_, f32 g_, f32 b_, f32 a_ = 1.0f) : r(r_), g(g_), b(b_), a(a_) {}
    static constexpr Color White() { return Color(1.0f, 1.0f, 1.0f, 1.0f); }
    static constexpr Color Black() { return Color(0.0f, 0.0f, 0.0f, 1.0f); }
    static constexpr Color Red()   { return Color(1.0f, 0.0f, 0.0f, 1.0f); }
    static constexpr Color Green() { return Color(0.0f, 1.0f, 0.0f, 1.0f); }
    static constexpr Color Blue()  { return Color(0.0f, 0.0f, 1.0f, 1.0f); }
};

struct Rect {
    f32 x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
    constexpr Rect() = default;
    constexpr Rect(f32 x_, f32 y_, f32 w_, f32 h_) : x(x_), y(y_), width(w_), height(h_) {}
    f32 Right() const { return x + width; }
    f32 Bottom() const { return y + height; }
    Vec2 Center() const { return Vec2(x + width * 0.5f, y + height * 0.5f); }
    Vec2 Size() const { return Vec2(width, height); }
};

struct AABB {
    Vec3 min;
    Vec3 max;

    AABB() {
        constexpr f32 maxF = std::numeric_limits<f32>::max();
        min = Vec3(maxF, maxF, maxF);
        max = Vec3(-maxF, -maxF, -maxF);
    }
    AABB(const Vec3& min_, const Vec3& max_) : min(min_), max(max_) {}

    void Expand(const Vec3& p) {
        min.x = std::min(min.x, p.x); min.y = std::min(min.y, p.y); min.z = std::min(min.z, p.z);
        max.x = std::max(max.x, p.x); max.y = std::max(max.y, p.y); max.z = std::max(max.z, p.z);
    }

    Vec3 Center() const { return (min + max) * 0.5f; }
    Vec3 Extents() const { return (max - min) * 0.5f; }

    bool Contains(const Vec3& p) const {
        return p.x >= min.x && p.x <= max.x &&
               p.y >= min.y && p.y <= max.y &&
               p.z >= min.z && p.z <= max.z;
    }

    bool Intersects(const AABB& other) const {
        return (min.x <= other.max.x && max.x >= other.min.x) &&
               (min.y <= other.max.y && max.y >= other.min.y) &&
               (min.z <= other.max.z && max.z >= other.min.z);
    }
};

template<typename T>
inline T Clamp(T value, T minVal, T maxVal) {
    return std::max(minVal, std::min(value, maxVal));
}

template<typename T>
inline T Lerp(T a, T b, f32 t) {
    return a + (b - a) * t;
}

inline f32 DegToRad(f32 degrees) { return degrees * 0.01745329251994329577f; }
inline f32 RadToDeg(f32 radians) { return radians * 57.2957795130823208768f; }

template<typename T, size_t Alignment>
struct AlignedAllocator {
    using value_type = T;

    AlignedAllocator() noexcept = default;

    template<typename U>
    AlignedAllocator(const AlignedAllocator<U, Alignment>&) noexcept {}

    template<typename U>
    struct rebind {
        using other = AlignedAllocator<U, Alignment>;
    };

    T* allocate(size_t n) {
        if (n == 0) return nullptr;
        size_t bytes = n * sizeof(T);
#if STRATA_PLATFORM_WINDOWS
        void* ptr = _aligned_malloc(bytes, Alignment);
#else
        size_t alignedBytes = ((bytes + Alignment - 1) / Alignment) * Alignment;
        void* ptr = std::aligned_alloc(Alignment, alignedBytes);
#endif
        if (!ptr) throw std::bad_alloc();
        return static_cast<T*>(ptr);
    }

    void deallocate(T* ptr, size_t) noexcept {
        if (!ptr) return;
#if STRATA_PLATFORM_WINDOWS
        _aligned_free(ptr);
#else
        std::free(ptr);
#endif
    }

    template<typename U>
    bool operator==(const AlignedAllocator<U, Alignment>&) const noexcept { return true; }

    template<typename U>
    bool operator!=(const AlignedAllocator<U, Alignment>&) const noexcept { return false; }
};

} // namespace StrataEngine

inline StrataEngine::Vec2 operator*(f32 scalar, const StrataEngine::Vec2& v) { return v * scalar; }
inline StrataEngine::Vec3 operator*(f32 scalar, const StrataEngine::Vec3& v) { return v * scalar; }
inline StrataEngine::Vec4 operator*(f32 scalar, const StrataEngine::Vec4& v) { return v * scalar; }
