#pragma once

#include "sync/SyncHttpClient.h"

SyncHttpClient::Response AccountRequest(const std::string& path, const std::string& body = {},
                                        const std::string& session = {},
                                        const std::string& license = {});

inline const char* AccountFailure(const SyncHttpClient::Response& response) {
    if (response.error == "timeout") return "Account server timed out. Please retry.";
    if (!response.status) return "Cannot connect to the account server.";
    if (response.status >= 500) return "Account service temporarily unavailable.";
    return "Account request failed. Please retry.";
}
