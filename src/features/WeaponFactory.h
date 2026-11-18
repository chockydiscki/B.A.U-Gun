#pragma once

#include "Decima/Core/RTTIRefObject.h"
#include "Decima/PCore/Array.h"
#include "Decima/PCore/Ref.h"

namespace WeaponFactory {
    void OnGroupLoaded(const Array<Ref<RTTIRefObject>> &inObjects);
}
