#pragma once

#include <string>

class SystemProxyDetector {
public:
    static std::string GetProxyForUrl(const std::string& targetUrl = "");

private:
    static std::string QuerySystemProxy();
#if defined(__APPLE__)
    static std::string QueryMacProxy();
#elif defined(_WIN32)
    static std::string QueryWindowsProxy();
    static std::string ParseWindowsProxyString(const std::wstring& rawServer);
#else
    static std::string QueryLinuxProxy();
#endif
};
