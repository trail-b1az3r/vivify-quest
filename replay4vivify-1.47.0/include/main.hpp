#pragma once

#include "beatsaber-hook/utils.hpp"
#include "scotland2/modloader.h"

static constexpr auto logger = Paper::ConstLoggerContext(MOD_ID);

constexpr auto RendersFolder = "/sdcard/Renders";

#include "sombrero/FastQuaternion.hpp"
#include "sombrero/FastVector3.hpp"

using Vector3 = Sombrero::FastVector3;
using Quaternion = Sombrero::FastQuaternion;

extern bool recorderInstalled;
extern modloader::ModInfo modInfo;
