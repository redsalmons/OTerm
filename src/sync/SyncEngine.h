#pragma once

#include <string>
#include <set>
#include <vector>
#include <memory>
#include <mutex>
#include <thread>
#include <functional>
#include <condition_variable>
#include <nlohmann/json.hpp>
#include "SyncStore.h"
#include "SyncMembers.h"

// Orchestrates sync: pull-merge-push over ISyncStore, member endorsement,
// hybrid-K encryption, tombstones, debounce. Runs on a worker thread —
// every method is safe to call from the UI thread.
class SyncEngine {
public:
    static SyncEngine& Instance();

    // Space lifecycle — the account is the space (cfserver/SPEC.md §1.2).
    // EnrollAccount takes the {ns, secret} issued by /sync/enroll: an
    // unclaimed space is founded by this device, an existing one is joined
    // as a pending member awaiting manual endorsement. `sandbox` marks the
    // credential that enrolled — the space lives in the test database.
    bool EnrollAccount(const std::string& serverUrl, const std::string& ns,
                       const std::string& secret, bool sandbox,
                       std::string& errOut);
    bool LeaveSpace();
    bool ApproveMember(const std::string& pubkeyB64);
    bool RemoveMember(const std::string& pubkeyB64);

    // Sync control (UI thread safe)
    bool Enabled() const;
    void RequestSync(bool forcePush = false); // debounced full cycle
    void MarkDirty();                    // local config changed → schedule push
    void Flush();                        // final push + stop worker
    void Shutdown();

    // Status
    bool Syncing() const;
    long LastSyncAt() const;
    std::string LastError() const;
    std::vector<SyncMember> MembersSnapshot();
    std::vector<SyncMember> PendingSnapshot();

    // UI callbacks — invoked on the worker thread; owners must CallAfter.
    std::function<void()> OnDevicesChanged;
    std::function<void()> OnSettingsChanged;
    std::function<void(const std::string& name)> OnMemberJoined;

private:
    SyncEngine() = default;
    ~SyncEngine() = default;
    SyncEngine(const SyncEngine&) = delete;

    void WorkerMain();
    void EnsureWorker();
    bool EnsureStore();
    bool FullSync(std::string& errOut, bool forcePush);

    // pipeline stages (worker thread, m_mutex held by caller where noted)
    bool PullMembers(std::string& errOut);
    bool PushMembers(std::string& errOut);
    bool PullObject(const std::string& name, nlohmann::json& dataOut,
                    std::string& errOut,
                    std::set<std::string>* wrappedFpsOut = nullptr);
    bool PushObject(const std::string& name, const nlohmann::json& data,
                    std::string& errOut);
    bool PushManifest(const nlohmann::json& manifestBody,
                      const std::string& expected, std::string& errOut);

    // crypto envelope
    std::string SealData(const nlohmann::json& data);
    bool OpenData(const std::string& objBody, nlohmann::json& dataOut,
                  std::string& senderFpOut,
                  std::set<std::string>* wrappedFpsOut = nullptr);

    // merge
    bool MergeDevices(const nlohmann::json& remoteData);
    bool MergeSettings(const nlohmann::json& remoteData);
    nlohmann::json LocalDevicesPayload() const;
    nlohmann::json LocalSettingsPayload() const;

    std::unique_ptr<ISyncStore> m_store;
    SyncMembers m_members;
    mutable std::mutex m_membersMtx;   // guards m_members
    std::mutex m_storeMtx;             // guards m_store pointer init

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::thread m_worker;
    bool m_running = false;
    bool m_syncRequested = false;
    bool m_dirty = false;
    bool m_syncing = false;
    bool m_forcePush = false;
    std::string m_lastError;
    long m_lastSyncAt = 0;
};
