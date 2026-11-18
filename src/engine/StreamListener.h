#pragma once

#include "Decima/Core/IStreamingSystem.h"

class StreamListener final : public IStreamingSystem::Events {
public:
    static StreamListener &Get();

    void OnFinishLoadGroup(const Array<Ref<RTTIRefObject>> &inObjects) override;

    void OnBeforeUnloadGroup(const Array<Ref<RTTIRefObject>> &inObjects) override;
};
