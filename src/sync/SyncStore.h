#pragma once

#include <string>

// Transport abstraction for the sync protocol (cfserver/SPEC.md).
// Implementations: SyncCloud (HTTPS), future SyncLAN/SyncWebDAV.
class ISyncStore {
public:
    virtual ~ISyncStore() = default;

    // Returns true on 2xx. NotFound()/Conflict() reflect the last status.
    virtual bool GetManifest(std::string& bodyOut) = 0;
    virtual bool PutManifest(const std::string& body,
                             const std::string& expectedVersion) = 0; // "none" or int
    virtual bool GetObject(const std::string& name, std::string& bodyOut) = 0;
    virtual bool PutObject(const std::string& name, const std::string& body) = 0;

    virtual bool CreatePairCode(const std::string& payload, std::string& codeOut) = 0;
    virtual bool ClaimPairCode(const std::string& code, std::string& payloadOut) = 0;

    virtual int  LastHttpStatus() const = 0;
    virtual std::string LastError() const = 0;

    bool NotFound() const { return LastHttpStatus() == 404; }
    bool Conflict() const { return LastHttpStatus() == 409; }
};
