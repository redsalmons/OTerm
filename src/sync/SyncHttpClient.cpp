#include "SyncHttpClient.h"

#include <openssl/ssl.h>
#include <openssl/err.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <wincrypt.h>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "crypt32.lib")
typedef int socklen_t;
#else
#include <sys/socket.h>
#include <netdb.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <cerrno>
#endif

#include <cstring>
#include <memory>

namespace {

struct SslDeleter { void operator()(SSL* p) const { SSL_free(p); } };
struct SslCtxDeleter { void operator()(SSL_CTX* p) const { SSL_CTX_free(p); } };
struct FileDeleter { void operator()(FILE* p) const { if (p) fclose(p); } };

struct SocketGuard {
    int fd = -1;
    ~SocketGuard() {
        if (fd >= 0) {
#ifdef _WIN32
            closesocket(fd);
#else
            close(fd);
#endif
        }
    }
};

void InitSocketsOnce() {
#ifdef _WIN32
    static bool done = false;
    if (!done) {
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
        done = true;
    }
#endif
}

// Bound every blocking phase: a stalled request must fail fast — one hung
// call would otherwise wedge the sync worker until the app is restarted.
constexpr int kTimeoutSec = 15;

void SetIoTimeout(int fd) {
#ifdef _WIN32
    DWORD ms = kTimeoutSec * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char*)&ms, sizeof(ms));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (const char*)&ms, sizeof(ms));
#else
    timeval tv{kTimeoutSec, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
}

bool ConnectWithTimeout(int fd, const sockaddr* addr, socklen_t len) {
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(fd, FIONBIO, &nb);
    const int rc = connect(fd, addr, len);
    const bool pending = rc != 0 && WSAGetLastError() == WSAEWOULDBLOCK;
#else
    const int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    const int rc = connect(fd, addr, len);
    const bool pending = rc != 0 && errno == EINPROGRESS;
#endif
    bool ok = rc == 0;
    if (pending) {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(fd, &w);
        timeval tv{kTimeoutSec, 0};
        if (select(fd + 1, nullptr, &w, nullptr, &tv) > 0) {
            int err = 0;
            socklen_t el = sizeof(err);
            ok = getsockopt(fd, SOL_SOCKET, SO_ERROR, (char*)&err, &el) == 0 &&
                 err == 0;
        }
    }
#ifdef _WIN32
    nb = 0;
    ioctlsocket(fd, FIONBIO, &nb);
#else
    fcntl(fd, F_SETFL, flags);
#endif
    return ok;
}

int ConnectTcp(const std::string& host, int port) {
    struct addrinfo hints = {}, *res = nullptr;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    std::string portStr = std::to_string(port);
    if (getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res) != 0) return -1;

    int fd = -1;
    for (struct addrinfo* p = res; p; p = p->ai_next) {
        fd = (int)socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) continue;
        if (ConnectWithTimeout(fd, p->ai_addr, (socklen_t)p->ai_addrlen)) {
            SetIoTimeout(fd);
            break;
        }
#ifdef _WIN32
        closesocket(fd);
#else
        close(fd);
#endif
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

#ifdef _WIN32
// vcpkg OpenSSL has no default trust store on Windows; load the
// OS ROOT certificate store into ctx.
void LoadWindowsRootCerts(SSL_CTX* ctx) {
    HCERTSTORE store = CertOpenSystemStoreW(0, L"ROOT");
    if (!store) return;
    X509_STORE* x509Store = SSL_CTX_get_cert_store(ctx);
    PCCERT_CONTEXT certCtx = nullptr;
    while ((certCtx = CertEnumCertificatesInStore(store, certCtx))) {
        const unsigned char* der = certCtx->pbCertEncoded;
        X509* x509 = d2i_X509(nullptr, &der, (long)certCtx->cbCertEncoded);
        if (x509) {
            X509_STORE_add_cert(x509Store, x509);
            X509_free(x509);
        }
    }
    CertCloseStore(store, 0);
}
#endif

} // namespace

SyncHttpClient::SyncHttpClient(const std::string& baseUrl) {
    std::string url = baseUrl;
    // Only HTTPS may carry sync or activation credentials.
    auto pos = url.find("://");
    if (pos != std::string::npos) {
        m_tls = url.compare(0, pos, "https") == 0;
        url = url.substr(pos + 3);
    }
    // strip trailing slash / path
    auto slash = url.find('/');
    if (slash != std::string::npos) url = url.substr(0, slash);
    auto colon = url.rfind(':');
    if (colon != std::string::npos) {
        m_port = std::atoi(url.substr(colon + 1).c_str());
        m_host = url.substr(0, colon);
    } else {
        m_host = url;
        m_port = m_tls ? 443 : 80;
    }
    InitSocketsOnce();
}

SyncHttpClient::~SyncHttpClient() = default;

SyncHttpClient::Response SyncHttpClient::Request(
    const std::string& method,
    const std::string& path,
    const std::map<std::string, std::string>& headers,
    const std::string& body) {
    Response resp;
    if (!m_tls || m_host.empty()) {
        resp.error = "HTTPS required";
        return resp;
    }

    SocketGuard sock;
    sock.fd = ConnectTcp(m_host, m_port);
    if (sock.fd < 0) {
        resp.error = "tcp connect failed";
        return resp;
    }

    // --- build request ---
    std::string req = method + " " + path + " HTTP/1.1\r\n";
    req += "Host: " + m_host + "\r\n";
    req += "Connection: close\r\n";
    if (!headers.count("Content-Type")) req += "Content-Type: application/json\r\n";
    for (const auto& h : headers) {
        req += h.first + ": " + h.second + "\r\n";
    }
    if (!body.empty()) {
        req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    req += "\r\n";
    req += body;

    // --- transport ---
    std::string raw;
    char buf[8192];
    {
        SSL_CTX* rawCtx = SSL_CTX_new(TLS_client_method());
        std::unique_ptr<SSL_CTX, SslCtxDeleter> sslCtx(rawCtx);
        if (!rawCtx) {
            resp.error = "ssl ctx";
            return resp;
        }
        SSL_CTX_set_verify(rawCtx, SSL_VERIFY_PEER, nullptr);
        SSL_CTX_set_default_verify_paths(rawCtx);
#ifdef _WIN32
        LoadWindowsRootCerts(rawCtx);
#endif

        std::unique_ptr<SSL, SslDeleter> ssl(SSL_new(rawCtx));
        if (!ssl) {
            resp.error = "ssl new";
            return resp;
        }
        SSL_set_fd(ssl.get(), sock.fd);
        SSL_set_tlsext_host_name(ssl.get(), m_host.c_str());
        auto* param = SSL_get0_param(ssl.get());
        if (X509_VERIFY_PARAM_set1_ip_asc(param, m_host.c_str()) != 1 &&
            SSL_set1_host(ssl.get(), m_host.c_str()) != 1) {
            resp.error = "invalid TLS host";
            return resp;
        }
        if (SSL_connect(ssl.get()) != 1) {
            resp.error = "tls handshake";
            return resp;
        }
        size_t sent = 0;
        while (sent < req.size()) {
            int n = SSL_write(ssl.get(), req.data() + sent,
                              (int)(req.size() - sent));
            if (n <= 0) {
                resp.error = "write failed";
                return resp;
            }
            sent += (size_t)n;
        }
        bool clean = false;
        for (;;) {
            int n = SSL_read(ssl.get(), buf, sizeof(buf));
            if (n <= 0) {
                // ZERO_RETURN = orderly close; anything else (incl. recv
                // timeout) means the body may be truncated — fail loudly.
                clean = SSL_get_error(ssl.get(), n) == SSL_ERROR_ZERO_RETURN;
                break;
            }
            raw.append(buf, (size_t)n);
        }
        if (!clean) {
            resp.error = "read error";
            return resp;
        }
    }

    // --- parse status line + headers ---
    auto firstLineEnd = raw.find("\r\n");
    if (firstLineEnd == std::string::npos) {
        resp.error = "bad response";
        return resp;
    }
    // "HTTP/1.1 200 OK"
    auto sp1 = raw.find(' ');
    if (sp1 == std::string::npos) {
        resp.error = "bad status line";
        return resp;
    }
    resp.status = std::atoi(raw.c_str() + sp1 + 1);

    auto hdrEnd = raw.find("\r\n\r\n");
    if (hdrEnd == std::string::npos) {
        resp.error = "bad headers";
        return resp;
    }
    std::string headerBlock = raw.substr(0, hdrEnd);
    resp.body = raw.substr(hdrEnd + 4);

    // Handle chunked transfer encoding if present
    if (headerBlock.find("chunked") != std::string::npos) {
        std::string out;
        const char* p = resp.body.c_str();
        for (;;) {
            char* end = nullptr;
            long chunk = strtol(p, &end, 16);
            if (chunk <= 0) break;
            const char* data = strstr(p, "\r\n");
            if (!data) break;
            data += 2;
            out.append(data, (size_t)chunk);
            p = data + chunk;
        }
        if (!out.empty()) resp.body = std::move(out);
    }
    return resp;
}
