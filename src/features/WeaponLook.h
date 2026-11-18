#pragma once

#include "Decima/Core/RTTIRefObject.h"
#include "Decima/PCore/Array.h"
#include "Decima/PCore/Ref.h"

#include <nlohmann/json.hpp>

#include <string>

namespace WeaponLook {
    bool Install();

    void Register(void *inWeaponParameter, const std::string &inKey, const nlohmann::json &inLook);

    void OnGroupLoaded(const Array<Ref<RTTIRefObject>> &inObjects, bool inUnloading);
}
