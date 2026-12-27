# OceanTerm 全平台系统级代理兼容设计方案

> 状态：方案设计，待实施确认  
> 目标平台：macOS / Windows / Linux  
> 涉及模块：账户与认证（AccountHttp）、云配置同步（SyncCloud / SyncHttpClient）

---

## 1. 背景与问题定义

OceanTerm 在客户端运行过程中需要访问公网服务，包括：
1. **官方账户体系与 OAuth**：GitHub Device Flow、账户信息查询、Pro 授权与激活验证（目标：`https://oterm-home.freedomsalmon.com` 与 `https://github.com`）。
2. **E2EE 配置同步空间**：拉取/推送 Manifest、成员公钥表（keys）、设备列表加密数据（devices）及全局配置（settings）（目标：Cloudflare Worker 托管的同步端点）。

在多数网络环境（如国内网络、企业内网、合规防火墙环境下），直接连接海外 Cloudflare / GitHub 常常受阻或超时，用户通常在操作系统中开启了系统级代理（HTTP/HTTPS 代理或 SOCKS5 代理，如 Clash、V2Ray、Surge、Shadowsocks 或企业 PAC 代理）。

---

## 2. 现状与 Root Cause 分析

### 2.1 现状缺陷盘点

| 模块 / 文件 | 底层依赖 | 当前代理处理方式 | 根因 (Root Cause) 与后果 |
|---|---|---|---|
| **云同步客户端**<br>`src/sync/SyncHttpClient.cpp` | 原生 BSD/WinSock + OpenSSL | **完全直连 (无代理)** | 纯手写阻塞式 TCP + TLS 套接字，通过 `getaddrinfo` + `connect` 直连 IP:443。用户开系统代理时，该模块完全绕过代理，导致**同步彻底失败或超时**。 |
| **账户客户端**<br>`src/AccountHttp.cpp` | `libcurl` | 局部静态 `SystemProxy()` | 存在以下 4 个具体缺陷（见 2.2 节）。 |
| **SSH / SFTP**<br>`SSHTerminalContainer.cpp` / `AsynchronousSFTPTask.cpp` | `wxSocketClient` + `libssh2` | **直连 22 端口** | 系统 HTTP 代理默认不转发非 HTTP 的 22 端口流量，当前未提供 SSH 级 SOCKS5/HTTP CONNECT 代理配置项。 |

### 2.2 `AccountHttp.cpp` 中 `SystemProxy()` 的 4 处根因分析

1. **单次静态缓存导致运行期无法感知网络变更**：
   ```cpp
   // AccountHttp.cpp:135
   static const std::string proxy = SystemProxy();
   ```
   局部 `static const` 仅在应用启动后执行首次请求时读取一次。若用户在启动后才开启代理软件、或者代理端口发生变化，进程内缓存永久不会更新，导致死连失效端口或持续直连失败。
2. **缺失 SOCKS5 系统代理探测**：
   - **macOS**：仅判断 `kSCPropNetProxiesHTTPEnable` 与 `kSCPropNetProxiesHTTPSEnable`，若用户仅开启 SOCKS 代理（`kSCPropNetProxiesSOCKSEnable`），直接返回空。
   - **Windows**：仅匹配 `https=`，若注册表配置为纯 SOCKS 代理（如 `socks=127.0.0.1:1080`），同样无法识别。
3. **Windows 注册表复合代理字符串解析缺陷**：
   Windows 下 `ProxyServer` 格式可能为：`http=127.0.0.1:7890;socks=127.0.0.1:7891`。若缺少 `https=`，代码中 `picked` 仍为整串分号隔开的文本，直接传给 `CURLOPT_PROXY` 会引发 curl 无法解析代理 URL 错误。
4. **Linux 桌面启动无法读取环境变量**：
   Linux 分支硬编码返回 `{}`，完全依赖终端里的 `http_proxy`/`https_proxy` 环境变量。但用户通过桌面快捷方式（.desktop）启动应用时，通常不会继承终端 Shell 配置文件中的环境变量。

---

## 3. 设计原则

1. **禁止防御性编程**：定位明确系统代理来源，正确提取并传递给网络引擎，不做多余的错误吞噬与猜测。
2. **消除重复网络栈**：全平台均已链接成熟稳定的 `libcurl`，坚决不再维护自写的原生 OpenSSL HTTP 客户端。
3. **多平台无缝兼容**：macOS（SystemConfiguration 框架）、Windows（Internet Settings 注册表 / WinINet）、Linux（环境变量 + 标准代理解析）。
4. **即时动态生效**：代理配置支持动态获取（引入毫秒级微缓存避免频繁系统调用，但不永久死锁）。

---

## 4. 详细技术方案

```text
┌───────────────────────────────┐     ┌───────────────────────────────┐
│     AccountRequest (账户)     │     │      SyncCloud (云同步)       │
└───────────────┬───────────────┘     └───────────────┬───────────────┘
                │                                     │
                ▼                                     ▼
        libcurl (已统一)                       SyncHttpClient (重构为 libcurl)
                │                                     │
                └──────────────────┬──────────────────┘
                                   │
                                   ▼ 查询代理配置
                    ┌──────────────────────────────┐
                    │     SystemProxyDetector      │
                    │   (跨平台动态系统代理检测器)   │
                    └──────────────┬───────────────┘
                                   │
         ┌─────────────────────────┼─────────────────────────┐
         ▼ (macOS)                 ▼ (Windows)               ▼ (Linux)
 SCDynamicStoreCopyProxies    HKCU Internet Settings      环境变量
 (HTTPS -> HTTP -> SOCKS)     (健壮多协议解析)            (https_proxy / all_proxy)
```

### 4.1 第一步：统一底层 HTTP 通信栈（淘汰原生 Socket 重写）

- **改造对象**：`src/sync/SyncHttpClient.cpp`
- **实现方式**：
  - `SyncHttpClient::Request(...)` 内部统一使用 `libcurl`（与 `AccountHttp.cpp` 一致）。
  - 支持直接继承 `libcurl` 对 HTTP/1.1、HTTP/2、TLS 证书校验以及系统代理的标准化处理能力。
  - 删除 `SyncHttpClient.cpp` 里的 300 多行原始套接字操作、Windows 根证书手动导入以及 HTTP 分块解析代码，显著精简工程代码。

### 4.2 第二步：实现跨平台 `SystemProxyDetector`

在 `src/SystemProxyDetector.h` 和 `src/SystemProxyDetector.cpp` 中封装统一检测器：

```cpp
class SystemProxyDetector {
public:
    // 获取当前系统的 HTTP/HTTPS 代理 URL，例如：
    // - "http://127.0.0.1:7890"
    // - "socks5h://127.0.0.1:1080"
    // 返回空字符串表示直连（无代理）
    static std::string GetProxyForUrl(const std::string& targetUrl = "");
};
```

#### 各平台实现策略：

#### A. macOS (`__APPLE__`)
使用 `SystemConfiguration` 框架：
1. `SCDynamicStoreCopyProxies(nullptr)` 读取当前网络代理字典。
2. 优先匹配顺序：
   - HTTPS 代理：`kSCPropNetProxiesHTTPSEnable` == 1 -> `kSCPropNetProxiesHTTPSProxy` + `kSCPropNetProxiesHTTPSPort`。
   - HTTP 代理：`kSCPropNetProxiesHTTPEnable` == 1 -> `kSCPropNetProxiesHTTPProxy` + `kSCPropNetProxiesHTTPPort`。
   - SOCKS 代理：`kSCPropNetProxiesSOCKSEnable` == 1 -> `kSCPropNetProxiesSOCKSProxy` + `kSCPropNetProxiesSOCKSPort`，格式化为 `socks5h://host:port`（由代理端进行远端 DNS 解析，避免本地 DNS 污染）。
3. 检查异常主机绕过名单 `kSCPropNetProxiesExceptionsList`。

#### B. Windows (`_WIN32`)
读取 `HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Internet Settings`：
1. 检查 `ProxyEnable == 1`。
2. 读取 `ProxyServer` 字符串，正确解析两种格式：
   - 统一格式：`127.0.0.1:7890` -> 作为默认 HTTP/HTTPS 代理。
   - 协议分流格式：分号分隔键值对（如 `http=127.0.0.1:7890;https=127.0.0.1:7890;socks=127.0.0.1:1080`）。
     - 若包含 `https=`，取对应地址。
     - 若无 `https=` 但有 `http=`，退回使用 `http=`。
     - 若仅有 `socks=`，构造 `socks5h://` 格式。
3. 检查 `ProxyOverride` 排除名单（如 `localhost;127.0.0.1;<local>`）。

#### C. Linux (`__linux__`)
1. 检查环境变量：优先按顺序获取 `all_proxy`、`ALL_PROXY`、`https_proxy`、`HTTPS_PROXY`、`http_proxy`、`HTTP_PROXY`。
2. 若为桌面应用环境，检查主流桌面环境代理键值。

#### D. 动态刷新与微缓存机制
- 避免每次小请求都调用一次 macOS 的 `SCDynamicStore` 或 Windows 注册表 API。
- 引入 2~5 秒的简易 TTL（Time-To-Live）缓存：
  - 5 秒内的请求复用缓存结果。
  - 超过 5 秒后在请求发起前重新拉取系统配置。
  - 彻底解决开启/关闭代理软件时应用需要重启的顽疾。

### 4.3 第三步：接入与调用

在 `AccountHttp.cpp` 及重构后的 `SyncHttpClient.cpp` 中统一调用：
```cpp
std::string proxy = SystemProxyDetector::GetProxyForUrl(targetUrl);
if (!proxy.empty()) {
    curl_easy_setopt(curl, CURLOPT_PROXY, proxy.c_str());
} else {
    // 显式清空，防止 libcurl 内部残留或误读异常环境
    curl_easy_setopt(curl, CURLOPT_PROXY, nullptr);
}
```

---

## 5. 预期效果与验证方案

1. **账户登录与激活**：在开启 Clash / V2Ray 等代理（HTTP 或 SOCKS5 模式）下，GitHub Device Flow 授权与账户激活无阻塞完成。
2. **云同步闭环**：在代理网络下，多台设备均能正常拉取与推送 `keys`、`devices`、`settings`，无任何 TLS 握手与连接超时错误。
3. **动态网络切换**：在应用打开状态下，将系统代理开启或关闭，5 秒后发起手动同步或定时同步，流量自动切换生效。
