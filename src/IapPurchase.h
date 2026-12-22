#pragma once

#include <future>
#include <cstdint>
#include <functional>
#include <string>

// StoreKit 2 purchase result (codes mirror StoreKitIAP.swift).
struct IapResult {
    enum Code {
        Ok = 0,
        BadToken = 1,
        NoProduct = 2,
        Unverified = 3,
        Cancelled = 4,
        Pending = 5,
        Failed = 6,
        NotFound = 8,
        WrongAccount = 9,
    };
    int status = Failed;
    uint64_t transaction = 0;
    std::string jws;              // signedTransaction for /api/v1/iap/verify
};

namespace Iap {
enum class Action { Buy, Restore, Recover, Price };
struct State {
    const char* message = "";
    bool busy = false;
    bool refresh = false;
    bool awaitingDelivery = false;
    bool sessionExpired = false;
};

void Initialize();
void Shutdown();
void SetSession(const std::string& session);
void Start(Action action);
State Current();
void Observe(std::function<void(State)> observer);
std::future<IapResult> Price();
}
