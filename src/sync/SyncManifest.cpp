#include "SyncManifest.h"

using json = nlohmann::json;

bool SyncManifest::Parse(const std::string& body) {
    try {
        json j = json::parse(body);
        version = j.value("version", 0L);
        objects.clear();
        if (j.contains("objects") && j["objects"].is_object()) {
            for (auto& [name, meta] : j["objects"].items()) {
                SyncObjectMeta m;
                m.version = meta.value("version", 0L);
                m.sha256 = meta.value("sha256", "");
                m.updated_at = meta.value("updated_at", 0L);
                objects[name] = m;
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

std::string SyncManifest::Serialize() const {
    json j;
    j["version"] = version;
    j["objects"] = json::object();
    for (const auto& [name, m] : objects) {
        j["objects"][name] = {
            {"version", m.version},
            {"sha256", m.sha256},
            {"updated_at", m.updated_at}
        };
    }
    return j.dump();
}

bool SyncManifest::HasObject(const std::string& name) const {
    return objects.count(name) > 0;
}

const SyncObjectMeta* SyncManifest::Get(const std::string& name) const {
    auto it = objects.find(name);
    return it == objects.end() ? nullptr : &it->second;
}

void SyncManifest::Set(const std::string& name, long version,
                       const std::string& sha256, long updated_at) {
    objects[name] = SyncObjectMeta{version, sha256, updated_at};
}
