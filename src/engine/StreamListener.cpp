#include "engine/StreamListener.h"

#include "core/Config.h"
#include "core/Log.h"
#include "engine/Reflection.h"
#include "features/FieldPatches.h"
#include "features/TextureFactory.h"
#include "features/WeaponFactory.h"
#include "features/WeaponLook.h"

#include <algorithm>
#include <map>
#include <mutex>

static std::mutex gGroupMutex;
static uint64_t gGroupCounter = 0;

StreamListener &StreamListener::Get() {
    static StreamListener instance;
    return instance;
}

struct GroupEvent {
    const Array<Ref<RTTIRefObject>> *objects;
    bool unloading;
};

static void LogTypeHistogram(const GroupEvent &inEvent, uint64_t inGroupNumber,
                             const std::map<std::string, uint32_t> &inHistogram) {
    static constexpr size_t kMaxLineLength = 4000;
    std::string line;
    for (const auto &[typeName, count]: inHistogram)
        line += std::format(" {}x{}", typeName, count);
    if (line.size() > kMaxLineLength)
        line = line.substr(0, kMaxLineLength) + " ...";
    Log::Info("{} #{} ({} objects):{}", inEvent.unloading ? "UNLOAD" : "LOAD", inGroupNumber, inEvent.objects->size(), line);
}

static void HandleGroup(void *inEvent) {
    const auto &event = *static_cast<GroupEvent *>(inEvent);
    const auto &settings = Config::Get();
    const uint64_t groupNumber = ++gGroupCounter;
    std::map<std::string, uint32_t> histogram;

    for (size_t index = 0; index < event.objects->size(); index++) {
        const auto object = const_cast<RTTIRefObject *>(&*(*event.objects)[index]);
        const auto type = Reflection::TypeOf(object);
        if (!type)
            continue;
        const auto typeName = Reflection::NameOf(type);

        if (settings.logTypeHistogram)
            histogram[typeName]++;

        if (std::ranges::find(settings.watchTypes, typeName) != settings.watchTypes.end())
            Log::Info("{} #{} {} {} @{}", event.unloading ? "UNLOAD" : "LOAD", groupNumber, typeName, object->ObjectUUID,
                      static_cast<void *>(object));

        if (!event.unloading)
            FieldPatches::OnObjectLoaded(object, type);
    }

    if (!event.unloading) {
        WeaponFactory::OnGroupLoaded(*event.objects);
        TextureFactory::OnGroupLoaded(*event.objects);
    }
    WeaponLook::OnGroupLoaded(*event.objects, event.unloading);

    if (settings.logTypeHistogram && !histogram.empty())
        LogTypeHistogram(event, groupNumber, histogram);
}

void StreamListener::OnFinishLoadGroup(const Array<Ref<RTTIRefObject>> &inObjects) {
    std::lock_guard lock(gGroupMutex);
    GroupEvent event{&inObjects, false};
    if (!Reflection::RunGuarded(HandleGroup, &event))
        Log::Info("ERROR: access violation while handling a loaded group (skipped rest of group)");
}

void StreamListener::OnBeforeUnloadGroup(const Array<Ref<RTTIRefObject>> &inObjects) {
    std::lock_guard lock(gGroupMutex);
    GroupEvent event{&inObjects, true};
    if (!Reflection::RunGuarded(HandleGroup, &event))
        Log::Info("ERROR: access violation while handling an unloading group");
}
