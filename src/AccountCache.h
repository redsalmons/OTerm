#pragma once

#include "DeviceConfig.h"
#include "LicenseIssuer.h"
#include <string>
#ifdef __linux__
#include <wx/secretstore.h>
#include <wx/log.h>
#endif

// Keep display data with its session in the OS vault. Neither is proof of Pro.
struct AccountCache {
    std::string token, lid, name;

    static std::string Key() { return std::string("account:") + kAccountOrigin; }

    static AccountCache Load() {
        std::string value;
#if defined(__linux__) && wxUSE_SECRETSTORE
        wxLogNull quiet;
        auto store = wxSecretStore::GetDefault();
        wxString user;
        wxSecretValue secret;
        if (store.IsOk() && store.Load(wxString::FromUTF8(Key()), user, secret))
            value = secret.GetAsString(wxConvUTF8).ToStdString(wxConvUTF8);
#else
        value = DeviceConfig::LoadCredential(Key());
#endif
        // Older releases stored just token:lid. Names may themselves contain ':'.
        if (value.find(':') != 64) return {};
        auto end = value.find(':', 65);
        return {value.substr(0, 64), value.substr(65, end - 65),
                end == std::string::npos ? "" : value.substr(end + 1)};
    }

    bool Save() const {
        const auto value = token + ":" + lid + ":" + name;
#if defined(__linux__) && wxUSE_SECRETSTORE
        wxLogNull quiet;
        auto store = wxSecretStore::GetDefault();
        return store.IsOk() && store.Save(wxString::FromUTF8(Key()), "OceanTerm",
                                          wxSecretValue(wxString::FromUTF8(value)));
#else
        return DeviceConfig::StoreCredential(Key(), value);
#endif
    }

    static void Clear() {
#if defined(__linux__) && wxUSE_SECRETSTORE
        wxLogNull quiet;
        auto store = wxSecretStore::GetDefault();
        if (store.IsOk()) store.Delete(wxString::FromUTF8(Key()));
#else
        DeviceConfig::DeleteCredential(Key());
#endif
    }
};
