#pragma once

#include "sync/SyncHttpClient.h"

SyncHttpClient::Response AccountRequest(const std::string& path, const std::string& body = {},
                                        const std::string& session = {});
