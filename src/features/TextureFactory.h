#pragma once

#include "Decima/Core/RTTIRefObject.h"
#include "Decima/PCore/Array.h"
#include "Decima/PCore/Ref.h"

#include <string>

namespace TextureFactory {
    void OnGroupLoaded(const Array<Ref<RTTIRefObject>> &inObjects);

    void *Get(const std::string &inFile);
}
