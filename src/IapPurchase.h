#pragma once

#include <future>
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
        Unsupported = 7,
    };
    int status = Failed;
    std::string jws;              // signedTransaction for /api/v1/iap/verify
};

// Runs the App Store purchase sheet on a background task; the returned
// future is fulfilled exactly once from an arbitrary thread.
std::future<IapResult> StartIapPurchase(const std::string& productId,
                                        const std::string& accountToken);
