#pragma once

#include "jsonconfig.hpp"

inline std::vector<std::pair<int, int>> Resolutions = {{640, 480}, {1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
inline std::vector<std::string_view> CameraModes = {"Normal", "Smooth Camera", "Third Person"};

enum struct VideoEncoder { AVC, HEVC, AV1, VP9 };
enum struct CameraMode { Headset, Smooth, ThirdPerson };
enum struct InputButton { None, SideTrigger, FrontTrigger, LowerButton, UpperButton, JoystickUp, JoystickDown, JoystickLeft, JoystickRight };
enum struct InputController { None, Left, Right };

DECLARE_JSON_STRUCT(Button) {
    VALUE(int, Button);
    VALUE(int, Controller);
};

DECLARE_JSON_STRUCT(ButtonPair) {
    VALUE(int, ForwardButton);
    VALUE(int, ForwardController);
    VALUE(int, BackButton);
    VALUE(int, BackController);
};

DECLARE_JSON_STRUCT(LevelSelection) {
    VALUE(std::string, ID);
    VALUE(int, Difficulty);
    VALUE(std::string, Characteristic);
    VALUE(std::string, ReplayDesc);
    VALUE(std::string, ReplayHash);
    VALUE(bool, Temporary);
};

DECLARE_JSON_STRUCT(ThirdPerPreset) {
    VALUE(JSON::Vector3, Position);
    VALUE(JSON::Vector3, Rotation);
};

DECLARE_JSON_CONFIG(Config) {
    JSON_CONFIG_VALUE(Version, int, "Config Version", 3);
    JSON_CONFIG_VALUE(CamMode, int, "Camera Mode", 0);
    JSON_CONFIG_VALUE(RenderQueue, std::vector<LevelSelection>, "Render Queue", {});
    JSON_CONFIG_VALUE(LastReplayHash, std::string, "Last Selected Replay Hash", "");
    JSON_CONFIG_VALUE(OverrideWidth, int, "Override Resolution Width", -1);
    JSON_CONFIG_VALUE(OverrideHeight, int, "Override Resolution Height", -1);

    JSON_CONFIG_VALUE(Smoothing, float, "Smoothing", 1, "The amount to smooth the camera by in smooth camera mode");
    JSON_CONFIG_VALUE(Correction, bool, "Correct Camera", true, "Whether to adjust the camera rotation to remove tilt");
    JSON_CONFIG_VALUE(TargetTilt, float, "Target Tilt", 10, "The degrees to tilt the camera (as if looking up/down) after correction");
    JSON_CONFIG_VALUE(Offset, JSON::Vector3, "Position Offset", JSON::Vector3(0, 0, -0.5), "The offset of the camera in smooth camera mode");
    JSON_CONFIG_VALUE(HideText, bool, "Hide Player Text", true, "Whether to hide the REPLAY player text for your own replays");
    JSON_CONFIG_VALUE(TextHeight, float, "Player Text Height", 3.5, "The height of the REPLAY player text when visible");
    JSON_CONFIG_VALUE(Avatar, bool, "Enable Avatar", true, "Shows avatar when in third person camera mode");

    JSON_CONFIG_VALUE(Walls, int, "Wall Style", 0, "What kind of walls to display when rendering");
    JSON_CONFIG_VALUE(Bloom, bool, "Bloom", true, "Whether to use PC bloom when rendering");
    JSON_CONFIG_VALUE(Mirrors, int, "PC Mirrors", 3, "PC mirrors level to use when rendering");
    JSON_CONFIG_VALUE(AntiAlias, int, "Anti-Aliasing", 3, "Anti-Aliasing level for the rendering output");
    JSON_CONFIG_VALUE(ShockwavesOn, bool, "Shockwaves Enabled", true);
    JSON_CONFIG_VALUE(Shockwaves, int, "Shockwaves", 1, "Whether to show shockwaves when rendering");
    JSON_CONFIG_VALUE(Resolution, int, "Resolution", 2, "The resolution to use when rendering (width x height)");
    JSON_CONFIG_VALUE(Bitrate, int, "Bitrate", 10000, "The bitrate in kbps to use when rendering");
    JSON_CONFIG_VALUE(FOV, float, "FOV", 70, "Only applies during renders");
    JSON_CONFIG_VALUE(FPS, int, "FPS", 60, "Only applies during renders");
    JSON_CONFIG_VALUE(
        Encoder,
        int,
        "Encoder",
        1,
        "H264 plays everywhere, HEVC looks better. AV1 and VP9 are encoded in software, which takes longer to render but gives files that browsers play"
    );
    // replaced by Encoder in version 3
    JSON_CONFIG_VALUE(HEVC, bool, "HEVC Encoder", true);
    JSON_CONFIG_VALUE(RecordReplays, bool, "Record Replays", true, "Whether to save your plays as replays (.bsrp), with your ReeSabers preset if you use one");

    JSON_CONFIG_VALUE(Pauses, bool, "Allow Pauses", false, "Whether to allow the game to pause while rendering");
    JSON_CONFIG_VALUE(Ding, bool, "Ding", false, "Plays a sound when renders are finished");

    JSON_CONFIG_VALUE(TimeButton, ButtonPair, "Skip Forward|Skip Backward", {}, "Skips around in the time while watching a replay");
    JSON_CONFIG_VALUE(TimeSkip, int, "Time Skip Amount", 5, "Number of seconds to skip per button press");
    JSON_CONFIG_VALUE(SpeedButton, ButtonPair, "Speed Up|Slow Down", {}, "Changes playback speed while watching a replay");
    JSON_CONFIG_VALUE(MoveButton, Button, "Movement Button", {}, "Enables moving to a desired third person position when held");
    JSON_CONFIG_VALUE(TravelButton, ButtonPair, "Travel Forward|Travel Backward", {}, "Moves the environment around you in third person");
    JSON_CONFIG_VALUE(TravelSpeed, float, "Travel Speed", 1, "The speed multiplier for the travel function");

    JSON_CONFIG_VALUE(ThirdPerPos, JSON::Vector3, "Third Person Position", JSON::Vector3(1, 2, -1));
    JSON_CONFIG_VALUE(ThirdPerRot, JSON::Vector3, "Third Person Rotation", JSON::Vector3(14, 335, 0));
    JSON_CONFIG_VALUE(ThirdPerPresets, StringKeyedMap<ThirdPerPreset>, "Third Person Presets", {});
    JSON_CONFIG_VALUE(CurrentThirdPerPreset, std::string, "Third Person Preset", "Default");

    JSON_CONFIG_VALUE(
        Simulation,
        bool,
        "Simulation Mode",
        false,
        "Disables score overriding when watching replays, basing the score only off of the movements you made"
    );
    JSON_CONFIG_VALUE(CleanFiles, bool, "Remove Temp Files", true);
};
