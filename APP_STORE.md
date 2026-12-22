# Mac App Store 准备与沙盒验证

当前阶段已提供独立的沙盒测试构建，以及商店签名和 PKG 打包入口。
这不表示功能适配、TestFlight 测试或 App Review 已完成。

## 本地沙盒测试版

### StoreKit 交易恢复与测试隔离

Build 7 起使用非消耗型商品 `com.oceanterm.pro.lifetime`（Apple ID `6850576886`）。
Worker 的 `APPLE_PRODUCT_ID` 必须与客户端一致。旧消耗型商品 `com.oceanterm.pro`
不能用于永久授权或恢复购买。

TestFlight 内购运行在 Sandbox，不是 Production。测试商品时使用
`OTERM_SANDBOX_BUNDLE_ID=com.oceanterm.app ./package_macos_appstore.sh sandbox`。
沙盒激活需要同时完成以下部署，未配置时默认拒绝，不会签发正式许可证：

1. 在独立的 D1 数据库依次应用 `cfserver/schema.sql`、`cfserver/sandbox.sql`。
   在 Worker 配置中将此库绑定为 `SANDBOX_DB`，绝不能与 `DB` 指向同一数据库。
2. 更新 oterm-licserver，设置 `APPLE_SANDBOX_TESTING=1`。保留 Apple 根证书、
   Bundle ID、App Apple ID 验证。部署新版 Worker，并配置 App Store Server Notifications V2
   沙盒通知到 `/api/v1/webhook/apple`。
3. 测试票据从首次验证起有效 24 小时，仅保存在 Mac 客户端内存中，不进入正式签发队列。
   过期后同一交易不会自动续期；重测需在 Apple 沙盒清除购买记录再购买。
   测试同步仅限账号服务器，离开测试空间后再使用正式同步。
4. 测试购买后关闭面板、重启、断网重试、等待批准、切换账号及退款。旧版本已完成的
   非消耗型交易可用原 Apple ID 和原 OTerm 账号点击“恢复购买”，无需重复付款。

在 Apple Silicon Mac 上运行离线购买状态机测试（模拟 StoreKit、HTTP 和本地授权）：

```sh
wx="$PWD/vcpkg_installed/arm64-osx/tools/wxwidgets/wx-config"
clang++ -std=c++20 -DOTERM_APPLE_IAP=1 -DOTERM_APPLE_PRODUCT_ID='"test.pro"' \
  -Isrc -Ivcpkg_installed/arm64-osx/include $("$wx" --cxxflags) \
  src/IapPurchase.cpp tests/macos/IapProbe.cpp $("$wx" --libs base) \
  -o build_sandbox_arm64/IapProbe && build_sandbox_arm64/IapProbe
```

### 仅测试 App Sandbox 权限

在已配置 `build_mac`、`build_x86` 和两套 vcpkg 依赖的 Mac 上运行：

```sh
./package_macos_appstore.sh sandbox
open build_sandbox/OceanTerm.app
```

脚本以 Release 模式重新构建两个架构，复用 Universal bundle 的依赖收集，然后生成独立输出：

- 应用：`build_sandbox/OceanTerm.app`
- Bundle ID：`com.oceanterm.app.sandbox-test`
- 显示名称：OceanTerm Sandbox
- 签名：本机 Developer ID，可用 `OTERM_SANDBOX_SIGN_IDENTITY` 覆盖

测试签名只用于本地验证，不能作为商店分发签名。此流程不公证、不上传。
原有 `build_universal` 发布包不会被重新打包。

权限定义在 `cmake/OceanTerm.entitlements`：

- App Sandbox。
- 出站网络连接，用于 SSH/SFTP。
- 用户选择的文件或文件夹读写权限，用于文件对话框。
- App-scoped security-scoped bookmarks，用于恢复用户选择的文件夹授权。

没有添加绕过沙盒的临时例外或不受限制的文件访问权限。
文件传输窗口的“选择本地文件夹”通过系统选择框获得授权，并把 bookmark
原子写入应用配置目录下的 `folder-bookmarks.plist`。应用启动时先恢复授权，
再创建终端和传输窗口；过期 bookmark 会尝试更新，恢复失败会提示用户。
授权在进程内保持有效，关闭或切换传输窗口不会撤销后台传输所需的访问权；
退出时先清理传输任务，再释放授权。

授权根目录不显示向上的 `..`，需要访问另一个目录时重新选择。打不开目录时
保留当前可用目录并提示错误。损坏的授权文件不会被自动覆盖；
如果文件本身损坏，需要先备份并修复或移走该文件。
Windows/Linux 使用普通目录选择框；非沙盒 macOS 不创建授权 bookmark。

配置使用沙盒容器内的目录。现有应用的钥匙串 service 仍是
`com.oceanterm.app`，官网版与商店版的旧凭据迁移需要单独验证；
不要把配置容器隔离当作已经验证了钥匙串迁移。

## 可复现的能力检查

```sh
python3 tests/macos/run_sandbox_probe.py \
  --identity "Developer ID Application: bo yang (327627V6NR)"
```

测试程序直接编译项目的 `LocalTerminalManager.cpp`，分别以非沙盒和沙盒
签名运行。它只访问自己创建的测试文件和临时钥匙串项，通过本机回环地址
测试出站 TCP。测试完成后删除这些测试文件和钥匙串项。

结果记录在 `build_sandbox/probes/results.json`。

2026-11-12 在 Apple Silicon、macOS 26.5.2 上的结果：

| 检查 | 非沙盒对照 | 沙盒 |
| --- | --- | --- |
| 写入本进程 home/container 的测试文件 | 允许 | 允许 |
| 读取未授权的容器外测试文件 | 允许 | 拒绝，EPERM |
| 出站 TCP 到本机监听端口 | 允许 | 允许 |
| 新建、读取、删除测试钥匙串项 | 通过 | 通过 |
| 项目的 PTY 创建及 `/bin/sh` 命令执行 | 通过 | 通过 |
| shell 子进程读取同一外部文件 | 允许 | 拒绝 |

完整应用也已启动，创建沙盒内的配置，日志显示 PTY 文件描述符成功注册。
容器内 bookmark 的保存格式、跨进程恢复、授权根识别、释放、无效记录和
损坏文件处理已通过自动检查。用户确认系统选择框后的容器外授权测试也已通过：
首次选择、保存 bookmark、结束进程、重新启动、恢复授权、读取并清理测试文件。
可按以下方式复测：

```sh
mkdir -p build_sandbox/folder-access-fixture
build_sandbox/probes/sandbox.app/Contents/MacOS/SandboxProbe \
  --choose-folder "$PWD/build_sandbox/folder-access-fixture"
build_sandbox/probes/sandbox.app/Contents/MacOS/SandboxProbe --verify-folder
```

在选择框中确认测试目录后，第一次运行写入一个随机命名的测试文件并保存
授权；第二次运行恢复授权、读取并删除测试文件，同时清理测试授权记录。
取消选择不会授权目录；不要把取消或未完成的测试记为通过。

## SSH/SFTP 本机集成测试

测试直接使用项目的 `AsynchronousSFTPTask` 队列，通过临时 Paramiko 服务
验证 SSH 密码认证、SFTP 上传和下载。服务仅监听 `127.0.0.1`，host key、
密码和远端文件目录均为临时测试数据，不使用已有服务器和凭据。

```sh
python3 -m venv build_sandbox/ssh-test-env
build_sandbox/ssh-test-env/bin/python -m pip install paramiko
build_sandbox/ssh-test-env/bin/python tests/macos/run_sftp_probe.py \
  --identity "Developer ID Application: bo yang (327627V6NR)"
```

本机沙盒测试已通过：含中文文件名的 21,504 字节文件上传、下载后逐字节一致。
结果在 `build_sandbox/probes/sftp-result.log`。这验证了真实协议与应用传输队列，
但没有覆盖公网服务器、私钥认证、容器外传输目录、全部 shell 配置、Intel
运行或旧版 macOS；也不代表 Apple 审核已认可这些行为。

## 生成商店提交候选包

先在 Apple Developer 中准备：

1. 显式 macOS App ID：`com.oceanterm.app`。
2. Apple Distribution（或适用的 Mac App Distribution）证书及私钥。
3. Mac Installer Distribution 证书及私钥。
4. 对应该 App ID 和应用分发证书的 Mac App Store 分发描述文件。

```sh
OTERM_STORE_SIGN_IDENTITY="Apple Distribution: Your Name (TEAMID)" \
OTERM_STORE_INSTALLER_IDENTITY="3rd Party Mac Developer Installer: Your Name (TEAMID)" \
OTERM_STORE_PROFILE="/absolute/path/OceanTerm.provisionprofile" \
OTERM_STORE_BUILD_NUMBER="2" \
./package_macos_appstore.sh store
```

身份名称必须与钥匙串中的实际名称一致；应用签名身份也可使用 SHA-1。
`CFBundleShortVersionString` 沿用 Universal 打包版本，`CFBundleVersion` 使用
指定的构建号，每次上传须使用新的有效构建号。

脚本会检查描述文件的平台、有效期、分发类型、Bundle ID，以及签名证书
是否包含在描述文件内，再嵌入描述文件、签名并通过 `productbuild` 生成
`build_appstore/OceanTerm-<version>-<build>.pkg`。
动态库放在标准的 `Contents/Frameworks` 目录。

当前机器尚缺商店分发证书和 macOS 商店描述文件，因此真实商店签名、
PKG 和 Transporter 校验尚未实测。脚本不会自动创建 App Store Connect
记录、上传、送审或发布。

## 提交前剩余工作

- 用选定的容器外目录验证真实服务器传输（授权跨进程恢复测试已通过）。
- 明确商店版本地终端的操作范围，验证用户授权目录、shell 启动配置、
  外部命令、子进程和退出行为。现有测试表明可以保留基础 shell，
  但不能宣称拥有官网版本那样的整机访问能力。
- 验证公网 SSH/SFTP、私钥导入、密码保存及旧钥匙串/配置数据迁移。
- 使用商店证书和描述文件构建，检查 Transporter 校验结果，再进行
  TestFlight 测试。
- 准备 App Store Connect 的应用记录、截图、简介、支持网址、隐私政策、
  隐私问卷和加密出口合规信息；根据实际数据处理及加密用途填写。
- 在提交审核前核对第三方库许可证及所需声明。

参考：

- https://developer.apple.com/app-store/review/guidelines/#hardware-compatibility
- https://developer.apple.com/documentation/security/protecting-user-data-with-app-sandbox
- https://developer.apple.com/help/app-store-connect/manage-builds/upload-builds/
