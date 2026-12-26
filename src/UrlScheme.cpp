#include "UrlScheme.h"

#include <wx/app.h>
#include <wx/timer.h>
#include <wx/toplevel.h>
#include <wx/string.h>
#include <wx/utils.h>
#include <wx/filename.h>
#include <wx/file.h>

#include <cstring>
#include <string>

#ifdef __linux__
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <limits.h>
#endif

namespace {

constexpr const char* kSchemePrefix = "oterm://";

bool IsUrlArg(const char* arg) {
    return arg && std::strncmp(arg, kSchemePrefix, std::strlen(kSchemePrefix)) == 0;
}

const char* UrlArg(int argc, char** argv) {
    for (int i = 1; i < argc; ++i)
        if (IsUrlArg(argv[i])) return argv[i];
    return nullptr;
}

#ifdef _WIN32
// Mailslot: datagram queue with no connection state — the writer opens
// the name, drops the URL and exits; the owner polls it on a timer.
constexpr const wchar_t* kSlot = L"\\\\.\\mailslot\\oterm-url";

void RegisterScheme() {
    wchar_t exe[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return;
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\oterm", 0, nullptr, 0,
                        KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        const wchar_t* desc = L"URL:OceanTerm Protocol";
        RegSetValueExW(key, nullptr, 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(desc), (lstrlenW(desc) + 1) * 2);
        RegSetValueExW(key, L"URL Protocol", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(L""), sizeof(wchar_t));
        RegCloseKey(key);
    }
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\oterm\\shell\\open\\command",
                        0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        const std::wstring cmd = L"\"" + std::wstring(exe) + L"\" \"%1\"";
        RegSetValueExW(key, nullptr, 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(cmd.c_str()), (cmd.size() + 1) * 2);
        RegCloseKey(key);
    }
}

bool Forward(const char* url) {
    HANDLE h = CreateFileW(kSlot, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    WriteFile(h, url, static_cast<DWORD>(std::strlen(url)), &written, nullptr);
    CloseHandle(h);
    return true;
}

void ListenImpl(wxTopLevelWindow* window) {
    HANDLE slot = CreateMailslotW(kSlot, 0, MAILSLOT_WAIT_FOREVER, nullptr);
    if (slot == INVALID_HANDLE_VALUE) return;
    auto* timer = new wxTimer(window);
    window->Bind(wxEVT_TIMER, [slot](wxTimerEvent&) {
        DWORD count = 0;
        while (GetMailslotInfo(slot, nullptr, nullptr, &count, nullptr) && count > 0) {
            char buf[2048];
            DWORD read = 0;
            if (!ReadFile(slot, buf, sizeof(buf) - 1, &read, nullptr)) break;
            buf[read] = 0;
            if (IsUrlArg(buf)) UrlScheme::Activate();
        }
    }, timer->GetId());
    timer->Start(400);
}
#endif // _WIN32

#ifdef __linux__
// Abstract-namespace datagram socket: no filesystem node, disappears
// with the process.
constexpr const char* kSockName = "oterm-url";

sockaddr_un SockAddr() {
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path + 1, kSockName, std::strlen(kSockName) + 1);
    return addr;
}

void RegisterScheme() {
    char exe[PATH_MAX] = {};
    if (readlink("/proc/self/exe", exe, sizeof(exe) - 1) <= 0) return;
    const wxString dir = wxFileName::GetHomeDir() + "/.local/share/applications";
    wxFileName::Mkdir(dir, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    const wxString file = dir + "/oterm.desktop";
    const wxString content =
        "[Desktop Entry]\nName=OceanTerm\nType=Application\nNoDisplay=true\n"
        "Exec=" + wxString::FromUTF8(exe) + " %u\n"
        "MimeType=x-scheme-handler/oterm;\n";
    wxFile(file, wxFile::write).Write(content);
    wxExecute("xdg-mime default oterm.desktop x-scheme-handler/oterm", wxEXEC_ASYNC);
}

bool Forward(const char* url) {
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    const sockaddr_un addr = SockAddr();
    const ssize_t n = sendto(fd, url, std::strlen(url), 0,
                             reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    close(fd);
    return n > 0;
}

void ListenImpl(wxTopLevelWindow* window) {
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd < 0) return;
    const sockaddr_un addr = SockAddr();
    if (bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(fd);
        return;
    }
    auto* timer = new wxTimer(window);
    window->Bind(wxEVT_TIMER, [fd](wxTimerEvent&) {
        char buf[2048];
        ssize_t n;
        while ((n = recv(fd, buf, sizeof(buf) - 1, MSG_DONTWAIT)) > 0) {
            buf[n] = 0;
            if (IsUrlArg(buf)) UrlScheme::Activate();
        }
    }, timer->GetId());
    timer->Start(400);
}
#endif // __linux__
}

namespace UrlScheme {

void Register() {
#if defined(_WIN32) || defined(__linux__)
    RegisterScheme();
#endif
}

bool ForwardIfUrl(int argc, char** argv) {
#if defined(_WIN32) || defined(__linux__)
    const char* url = UrlArg(argc, argv);
    return url && Forward(url);
#else
    (void)argc; (void)argv;
    return false;
#endif
}

void Listen(wxTopLevelWindow* window) {
#if defined(_WIN32) || defined(__linux__)
    ListenImpl(window);
#else
    (void)window;
#endif
}

void Activate() {
    auto* top = wxTheApp ? dynamic_cast<wxTopLevelWindow*>(wxTheApp->GetTopWindow()) : nullptr;
    if (top) {
        top->Iconize(false);
        top->Raise();
    }
}

}
