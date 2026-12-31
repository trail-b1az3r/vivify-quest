#pragma once

#include "config-utils/config-utils.hpp"
#include "json.hpp"
#include "main.hpp"
#include "rapidjson-macros/macros.hpp"

// A config stored with rapidjson-macros instead of the reflectcpp used by config-utils 3, so files of older versions still load, and an unreadable value only resets itself instead of the whole file
namespace Replay4Vivify {
    template <class T>
    class ConfigValue {
       public:
        using ReflectionType = T;

        ConfigValue(void (*save)(), T& value, std::string name, T defaultValue, std::string hoverHint = "") :
            save(save),
            value(value),
            name(std::move(name)),
            defaultValue(std::move(defaultValue)),
            hoverHint(std::move(hoverHint)) {}
        ConfigValue(ConfigValue const&) = delete;

        T const& GetValue() const { return value; }
        T const& GetDefaultValue() const { return defaultValue; }
        std::string GetName() const { return name; }
        std::string GetHoverHint() const { return hoverHint; }

        void SetValue(T newValue, bool doSave = true) {
            value = std::move(newValue);
            if (doSave)
                save();
        }

       private:
        void (*save)();
        T& value;
        std::string name;
        T defaultValue;
        std::string hoverHint;
    };

    template <class T>
    class JSONConfig {
        static inline std::string path = "";

       public:
        static T& GetInstance() {
            static auto instance = new T();
            return *instance;
        }

        static void Init(modloader::ModInfo const& info) {
            path = get_config_path(info);
            if (fileexists(path)) {
                try {
                    ReadFromFile(path, GetInstance());
                } catch (std::exception const& err) {
                    logger.error("Error reading config: {} (from {})", err.what(), path);
                    // it's about to be overwritten
                    writefile(path + ".bak", readfile(path));
                }
            }
            Save();
        }

        static void Save() {
            if (path.empty())
                logger.error("Config was not initialized!");
            else if (!WriteToFile(path, GetInstance()))
                logger.error("Error saving config to {}", path);
        }
    };
}

// allows the setting creation functions from config-utils to be used
template <class T>
struct ConfigUtils::IsValueImpl<Replay4Vivify::ConfigValue<T>> : std::true_type {};

#define DECLARE_JSON_CONFIG(name)                             \
    struct name##_t;                                          \
    inline name##_t& get##name() {                            \
        return Replay4Vivify::JSONConfig<name##_t>::GetInstance(); \
    }                                                         \
    DECLARE_JSON_STRUCT(name##_t, Replay4Vivify::JSONConfig<name##_t>)

#define JSON_CONFIG_VALUE(name, type, jsonName, def, ...)   \
   private:                                                 \
    NAMED_VALUE_DEFAULT(type, stored##name, def, jsonName); \
                                                            \
   public:                                                  \
    Replay4Vivify::ConfigValue<type> name = {                    \
        &Save, stored##name, jsonName, _JSONValueAdder_stored##name::GetDefault() __VA_OPT__(, ) __VA_ARGS__}
