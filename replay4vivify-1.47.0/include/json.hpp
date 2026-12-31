#pragma once

#include "UnityEngine/Color.hpp"
#include "UnityEngine/Vector2.hpp"
#include "UnityEngine/Vector3.hpp"
#include "rapidjson-macros/macros.hpp"

// Unity structs that can be used as values in json structs. config-utils had these until it switched to reflectcpp in version 3
namespace JSON {
    DECLARE_JSON_STRUCT(Vector2) {
        NAMED_VALUE(float, x, NAME_OPTS("x", "X"));
        NAMED_VALUE(float, y, NAME_OPTS("y", "Y"));
        Vector2() = default;
        Vector2(float x, float y) : x(x), y(y) {}
        Vector2(UnityEngine::Vector2 const& other) : x(other.x), y(other.y) {}
        operator UnityEngine::Vector2() const { return {x, y}; }
    };

    DECLARE_JSON_STRUCT(Vector3) {
        NAMED_VALUE(float, x, NAME_OPTS("x", "X"));
        NAMED_VALUE(float, y, NAME_OPTS("y", "Y"));
        NAMED_VALUE(float, z, NAME_OPTS("z", "Z"));
        Vector3() = default;
        Vector3(float x, float y, float z) : x(x), y(y), z(z) {}
        Vector3(UnityEngine::Vector3 const& other) : x(other.x), y(other.y), z(other.z) {}
        operator UnityEngine::Vector3() const { return {x, y, z}; }
    };

    DECLARE_JSON_STRUCT(Color) {
        NAMED_VALUE(float, r, NAME_OPTS("r", "R"));
        NAMED_VALUE(float, g, NAME_OPTS("g", "G"));
        NAMED_VALUE(float, b, NAME_OPTS("b", "B"));
        NAMED_VALUE(float, a, NAME_OPTS("a", "A"));
        Color() = default;
        Color(float r, float g, float b, float a) : r(r), g(g), b(b), a(a) {}
        Color(UnityEngine::Color const& other) : r(other.r), g(other.g), b(other.b), a(other.a) {}
        operator UnityEngine::Color() const { return {r, g, b, a}; }
    };
}
