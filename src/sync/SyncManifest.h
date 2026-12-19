#pragma once

#include <string>
#include <map>
#include <nlohmann/json.hpp>

// Version index for a sync space (see cfserver/SPEC.md).
struct SyncObjectMeta {
    long version = 0;
    std::string sha256;
    long updated_at = 0;
};

struct SyncManifest {
    long version = 0;
    std::map<std::string, SyncObjectMeta> objects;

    bool Parse(const std::string& body);
    std::string Serialize() const;
    bool HasObject(const std::string& name) const;
    const SyncObjectMeta* Get(const std::string& name) const;
    void Set(const std::string& name, long version,
             const std::string& sha256, long updated_at);
};
