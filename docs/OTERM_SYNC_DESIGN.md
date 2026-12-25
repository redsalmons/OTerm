# OTerm 用户配置同步设计

> 状态：设计定稿，待实施
> 版本：v2（空间凭证改为账号派生 enroll，配对码废弃；E2EE 不变）
> 关联文档：`OTERM_COMMERCIAL_STRATEGY.md`（Private Sync 商业定位）、`cfserver/AUTH.md`（账号体系）

---

## 1. 目标与范围

在多台设备（macOS / Windows / Linux）之间自动同步用户配置，**以 OTerm 账号为实体、零配对操作、端到端加密**。

### 同步内容（第一版）

| 对象 | 内容 |
|---|---|
| 设备列表 | id、名称、分组、地址、端口、用户名、认证方式、排序 |
| 设备密码 | `password` 字段（加密） |
| 私钥内容 | 与密码同一字段（`auth_method=key` 时 `password` 存私钥），随密码覆盖 |
| 全局设置 | 主题、字体名、字号 |

### 明确不同步

- 工作空间布局（依赖 Split 重构，后续单独设计）
- 终端会话、输出历史、录制文件
- 本机临时状态、日志

### 非目标

- 实时协作（同步是配置层，不是会话层）
- 无账号/自建服务器同步（v2 起同步仅面向官方账号；自建场景不在本版范围）

---

## 2. 总体架构

```text
┌──────────┐         ┌─────────────────────┐         ┌──────────┐
│ 设备 A    │ ──PUT──▶│  同步服务端          │ ◀──GET── │ 设备 B    │
│ (macOS)  │ ◀──GET─ │  Cloudflare Worker   │ ──PUT──▶ │ (Linux)  │
└──────────┘         │  + D1 (零知识存储)    │         └──────────┘
                     └─────────────────────┘
              服务端只存密文，无法读取任何内容
```

- **服务端 = 哑存储**：只管鉴权（HMAC 签名）和按命名空间存取 JSON 密文，不理解内容、不记用户。
- **所有信任判断在客户端**：成员资格验证、加解密、合并都在本机完成。
- **服务端代码开源**（仓库 `cfserver/`），用户可自建到任意 HTTPS 服务或局域网。

### 部署形态

| 形态 | 面向用户 | 说明 |
|---|---|---|
| 官方托管（唯一） | 所有 Pro 账号 | Cloudflare Worker + D1，免费额度内零成本，登录即同步 |
| 自建服务器 | 暂不支持 | 协议保留 license-gated 空间（SPEC §1.1）；账号 enroll 仅官方服务端实现 |
| 局域网直连 | 后续版本 | `SyncStore` 接口预留，第一版不做 |

---

## 3. 身份体系

**没有 device_id 概念。设备身份 = 密钥对的公钥。**

每台设备持有**一对 RSA 密钥**（首次启用同步时生成，一把钥匙同时承担签名与加密）：

| 用途 | 算法 | 说明 |
|---|---|---|
| 签名 | RSA-PSS（SHA-256） | self_sig / 背书签名 / 数据发送者签名 |
| 加密 | RSA-OAEP（SHA-256） | 各成员公钥直接包裹数据密钥 K |
| 密钥规格 | RSA-3072 | RSA-2048 亦可，生成一次长期使用 |

```text
设备指纹 = SHA-256(公钥 DER)[:16] hex
           用于 UI 显示和日志，非独立字段
```

- 私钥永远不出设备，存储见 §9。
- 公钥公开登记到成员表（见 §5），公钥本身就是身份。
- 重装/删配置 = 新密钥对 = 新身份，重新登录账号即可回到空间（重新走背书）。

---

## 4. 命名空间与账号空间

### 同步空间（namespace）= 账号

```text
ns          = SHA256("sync:" + account_id)          # 服务端确定性派生
sync_secret = hex(HMAC-SHA256(sync_key, "sync:" + account_id))
```

- 一个账号恰好拥有一个空间；同账号的所有设备拿到同一份 `ns + secret`，天然同群。
- `account_id` 是不可变内部 id（首登身份的 `provider:subject`）：登录身份接力迁移（换 OAuth provider）只改 `oauth_identities` 绑定行，**空间不动**（见 AUTH.md）。
- 持有 secret 才能对空间发起请求，但 secret 本身**不产生解密能力**（见 §6）。
- 客户端不自造 ns/secret：登录后向 `GET /api/v1/sync/enroll`（session 认证 + Pro 校验）领取，服务端顺带完成空间登记（含抢占自愈，见 SPEC §1.2）。
- 第一台写入成员表的设备成为**创始设备（founder）**。

### 加群流程

```text
设备 A（首台） ：登录账号 + Pro → enroll → {ns, secret}
                → 生成 RSA 密钥对 → 自建成员表（founder=自己）
设备 B（新设备）：登录同一账号  → enroll → 同一 {ns, secret}
                → 生成自己的 RSA 密钥对
                → 拉成员表取 founder 条目指纹为信任锚
                → 把公钥以"待背书"状态写入 members
设备 A          ：下次同步时看到待背书条目 → RSA-PSS 签背书 → 写回
设备 A          ：UI 提示"新设备 X 等待授权" → 用户人工批准
                → RSA-PSS 签背书 → 写回
设备 B          ：被背书后转正，开始收到数据
```

- **没有任何配对码环节**：账号登录即入群，但**背书不做自动**——新设备必须经任一已生效成员在 UI 上人工批准才转正（拦截盗号注入的成员）。
- 未批准期间设备 B 可见"等待其他设备授权"状态；账号主人可随时拒绝并踢出。
- 新成员加入时，其他设备 UI 通知"新设备 X 已加入"，异常加入立即可见。

---

## 5. 成员表（members）

成员表是空间内的信任账本，本身是一个同步对象：`/v1/{ns}/obj/keys`。

```json
{
  "version": 7,
  "members": [
    {
      "pubkey":      "<RSA 公钥（身份 + 加密地址）>",
      "name":        "Steven's MacBook Pro   （可选展示名，可清空）",
      "self_sig":    "<私钥对 {pubkey, ns} 的 RSA-PSS 签名>",
      "endorsed_by": "<背书成员的 pubkey；创始设备无此字段>",
      "endorse_sig": "<背书成员私钥对 {pubkey, ns, joined_at} 的签名>",
      "joined_at":   1734567890
    }
  ]
}
```

### 客户端验证规则

拉取 members 后，每条目必须通过：

```text
1. self_sig    用条目自己的 pubkey 验证 → 证明登记者持有对应私钥（防伪冒格式）
2. endorse_sig 用 endorsed_by 的公钥验证 → 证明由某个有效成员批准（防注入）
3. 背书链回溯   endorsed_by 递归向上，最终必须落到创始成员
4. 创始成员     全表唯一无背书条目，公钥指纹与本地已钉 founder 一致（首见钉住，见 §4）
```

**任何一步不过 → 该条目从加密名单剔除，永远不会收到数据。**

### 背书链

```text
创始设备 F ──签──▶ A ──签──▶ B ──签──▶ C
```

- 任何有效成员都可为邀请的新设备背书（不限于 founder）。
- members 表的**变更**（增删成员、改名）必须由已生效成员私钥签名，服务端做格式校验、客户端做信任校验。
- **待背书条目**（只有 self_sig、无 endorse_sig）不算有效成员，不收数据；UI 显示"等待授权"，需已生效成员**人工批准**（无自动背书——批准即安全闸门，拦截盗号注入）。
- **踢出设备**：从 members 删除其条目，下一次推送的 K 不再为它包裹（见 §6），旧 wrapped K 全部作废。

---

## 6. 数据加密模型（混合加密）

每次推送生成一把**随机对称密钥 K**（32 字节），数据用 K 加密一次，K 用每个成员的 RSA 公钥各包一份。

### 推送

```text
1. 拉 members，取验证通过的 enc 名单（即全部有效成员 pubkey）
2. K = RAND_bytes(32)
3. ciphertext = AES-256-GCM(K, payload)
4. 对每个成员：wrapped_ks[成员pubkey] = RSA-OAEP(成员公钥, K)
5. 上传对象 {ciphertext, wrapped_ks, updated_at}

payload 内嵌发送者签名：
  payload = { data, sender_pubkey, sender_sig(RSA-PSS over data) }
  防止任何人伪造数据来源
```

### 拉取

```text
1. 在 wrapped_ks 里找自己 pubkey 对应的那一份
2. RSA-OAEP 私钥解出 K → AES-GCM 解密 → payload
3. 校验 payload.sender_sig（用 sender_pubkey）
4. sender_pubkey 必须是当前有效成员 → 才应用数据
```

### 同步对象

```text
/v1/{ns}/manifest.json     版本索引
/v1/{ns}/obj/keys          members 成员表（明文，公钥本就公开）
/v1/{ns}/obj/devices       设备列表密文（含加密凭据字段）
/v1/{ns}/obj/settings      全局设置密文
```

`devices` / `settings` 的对象体：

```json
{
  "ciphertext": "<AES-256-GCM(K, payload)>",
  "wrapped_ks": {
    "<成员A pubkey 指纹>": "<RSA-OAEP(K)>",
    "<成员B pubkey 指纹>": "<RSA-OAEP(K)>"
  },
  "updated_at": 1734567890
}
```

整个对象内容（连设备地址）对服务器不可见。

### manifest.json

```json
{
  "version": 21,
  "objects": {
    "keys":     { "version": 7,  "sha256": "...", "updated_at": ... },
    "devices":  { "version": 15, "sha256": "...", "updated_at": ... },
    "settings": { "version": 4,  "sha256": "...", "updated_at": ... }
  }
}
```

- `version` 全局单调递增。
- 客户端本地记录 `max_version_seen`，**收到更低版本直接拒绝（防回滚）**。

---

## 7. 服务端协议（SPEC 摘要）

### 接口

| 接口 | 说明 |
|---|---|
| `GET  /v1/{ns}/manifest` | 读版本索引 |
| `PUT  /v1/{ns}/manifest` | 写版本索引，带 `expected_version` 乐观并发校验，冲突返回 409 |
| `GET  /v1/{ns}/obj/{name}` | 读对象（keys / devices / settings） |
| `PUT  /v1/{ns}/obj/{name}` | 写对象，单对象上限 1MB |
| `GET  /v1/sync/enroll` | session 认证，返回本账号空间的 {ns, secret}（SPEC §1.2） |
| `POST /v1/rotate` | 轮换 sync_secret（v2，见 §10） |

### 请求鉴权

```text
X-OT-Secret: <sync_secret>          # bearer 令牌，TLS 保护传输
服务端只存 SHA256(sync_secret) 比对，不落明文
账号空间由 enroll 直接登记；license-gated bootstrap 保留为自建空间兜底（SPEC §1.1）
```

### 写入顺序

**先对象后 manifest**：PUT objects → PUT manifest。读者要么读到旧 manifest（本轮不同步），要么读到新 manifest 且对象已就位，不会读到"manifest 指新版本但对象还是旧的"。

### 并发推送（fetch-merge-write）

多设备同时推送时的强制流程：

```text
1. GET 远端 manifest + 目标对象       ← 先拉最新
2. 本地变更与远端合并（确定性合并，见 §8）
3. PUT 对象 + PUT manifest(expected_version)
   服务端 version != expected → 409 → 客户端重新拉、重合并、重试
```

---

## 8. 合并与冲突

### 确定性合并（收敛保证）

合并规则与设备数量、同步顺序无关，所有设备最终一致：

| 对象 | 规则 |
|---|---|
| devices | 按设备 `id` 逐条合并，`modified_at` 新的赢；平局按条目 `id` 字典序裁决 |
| 删除 | 墓碑 `{id, deleted:true, modified_at}` 参与同样的比较，30 天后物理清除 |
| settings | 整个对象 last-write-wins |

### 删除墓碑

删除不真删条目，打墓碑标记；否则其他设备本地残留的副本会被当成"新设备"复活。墓碑不带凭据密文。

### 时钟偏差

`modified_at` 用设备本地时钟。同一设备条目被两端在秒级内同时改的概率极低，可接受；后续可用服务端时间校准。

---

## 9. 密钥与凭据的保护

- **RSA 私钥（本机）**：macOS → Keychain；Windows → DPAPI vault；Linux → 主密码 AES-GCM，未设主密码时按 SSH 私钥惯例存 `0600` 权限文件。
- **设备凭据（传输）**：随 `devices` 对象整体经 K 加密，无独立字段级加密。
- **sync_secret（本机）**：存 vault（`StoreCredential`），不落明文。

---

## 10. 安全评估

### 信任模型

服务端 = **半可信**：它持有 ns + SHA256(secret)（bearer 鉴权），能读写密文、能拒绝服务，但在以下防护下**无法读取明文、无法伪造成员**。

| 服务端可见 | 服务端不可见 |
|---|---|
| 密文、公钥、ns、secret、IP、对象大小 | 数据明文、RSA 私钥、主密码、凭据 |

### 攻击面与对策

| 攻击 | 后果 | 对策 | 状态 |
|---|---|---|---|
| 服务器塞入自己公钥进 members | 收到 wrapped K → 解密全部数据 | members 变更需有效成员签名 + 客户端本地验背书链 | ✅ 设计内 |
| 服务器/他人伪造数据 | 污染设备列表、钓鱼 | payload 内嵌发送者 RSA-PSS 签名，sender 必须是有效成员 | ✅ 设计内 |
| 回滚攻击（发旧版本） | 复活已删配置 | manifest 单调递增 + 客户端本地 floor 版本 | ✅ 设计内 |
| 账号被盗用 | 攻击者 enroll 拿 ns+secret、注入公钥 | **背书需人工批准**——注入成员永远停在"等待授权"，用户可拒绝+踢出 | ✅ 设计内 |
| 全部已生效设备丢失 | 新设备 pending 无人能批准 → 空间锁死 | `POST /sync/reset`（reserved）：账号持有者可整体重置空间重建 founder | ⚠️ 需配套端点 |
| 服务端伪造 founder 换根 | 首见钉住失效 → 可塞入伪成员链 | 新成员加入通知 + 成员表异常可见；根治需带外通道，暂接受 | ⚠️ 已知限制 |
| 被踢设备持 secret 搞破坏 | 可写垃圾/删对象；但新 K 不为它包裹 → 解不开新数据、伪造不了成员签名 | v1 文档标注；v2 rotate 接口 | ⚠️ 已知限制 |
| secret 泄露 | 读写密文、DoS，但解不开内容、伪造不了签名 | 纵深防御（RSA 签名层独立于 secret） | ✅ 可接受 |
| 服务端 DoS/删库 | 数据丢失 | 每台客户端持有全量本地副本，任一设备在线即可恢复 | ✅ 架构天然抗 |
| name 字段明文 | 主机名元数据泄露给服务器 | name 可选、可清空 | ⚠️ 已披露 |

### 剩余风险说明

- **成员表公开**：服务器可见成员公钥数量与 name（如填写）。公钥不敏感；name 可留空。
- **信任根转移**：v1 配对码曾提供带外 founder 指纹锚点；v2 账号模式下信任根 = 账号 session 与服务端诚实性。缓解项：enroll 只发密文通行证（不解密能力）、新成员 UI 通知、成员列表可查。

---

## 11. 已知限制（写进 SPEC，v2 考虑）

1. **踢出设备的写权限**：被踢设备仍持 secret 可写垃圾（但读不到新数据）。v1 建议"彻底踢人=重置空间"；v2 加 `/v1/rotate`：保留成员私钥签名换 secret，新 secret 用 RSA 逐成员加密分发。
2. **时钟偏差**影响合并裁决：后续用服务端时间校准。
3. **局域网直连**未做：`SyncStore` 接口预留。
4. **官方托管依赖 Cloudflare**：国内连通性需实测；协议不绑平台，可整体迁移部署。

---

## 12. 客户端实现结构

```text
src/sync/
├── CryptoUtils.h/.cpp     # RSA 密钥对生成、PSS 签名/验签、OAEP 包钥/解钥、
│                          #   AES-256-GCM、HKDF、base64、随机数
│                          #   （DeviceConfig 现有 GCM 函数抽到此复用）
├── SyncStore.h            # 传输抽象：Get/Put/Exists
├── SyncCloud.h/.cpp       # wxWebRequest + OpenSSL HMAC，实现 §7 协议
├── SyncManifest.h/.cpp    # manifest 读写、版本比对、floor 检查
├── SyncMembers.h/.cpp     # 成员表解析、self_sig/背书链验证、待背书处理
├── SyncState.h/.cpp       # 本机状态：密钥对、last_manifest、墓碑、ns/secret
└── SyncEngine.h/.cpp      # 入口：Sync/MarkDirty/MergeDevices/ApplyRemote/背书流程
```

### 现有文件改动

| 文件 | 改动 |
|---|---|
| `DeviceConfig.cpp/h` | crypto 抽到 CryptoUtils；条目加 `modified_at`；`SaveToFile` 后 `MarkDirty` |
| `GlobalConfig` | `sync_enabled`、`sync_server`；ns+secret 入 vault |
| `SettingsDialog` | 同步页：开关、账号同步状态、成员列表（含"等待授权"条目 + 批准/拒绝按钮）、立即同步、上次同步时间 |
| `DeviceListPanel` | 远端合并后刷新 |
| `AppWindow` | 启动后台 `SyncEngine::Sync()`，退出 `Flush()` |
| `CMakeLists.txt` | 加 `src/sync/*` |

---

## 13. 实施顺序

```text
Step 1  cfserver/：SPEC.md + Worker 实现 + D1 schema + wrangler.toml
        （本地 wrangler dev 自测；部署由维护者执行）
Step 2  CryptoUtils（RSA/AES-GCM/HKDF/base64）+ SyncStore/SyncCloud/SyncManifest/SyncState
Step 3  SyncMembers（密钥对生成、自签、背书、链验证）
Step 4  SyncEngine（pull/push/merge/tombstone/防抖）
Step 5  DeviceConfig modified_at + dirty 通知；settings 同步
Step 6  SettingsDialog 同步页（账号同步状态）+ DeviceListPanel 刷新
Step 7  双 config 目录模拟两台设备联调：推送/拉取/冲突/删除/踢出/回滚
Step 8  部署 Worker → curl 连通性实测（含国内网络）→ 三平台验证
```

### 验收

- 两台设备端到端：设备列表 + 凭据 + 设置互相同步
- 三台设备并发推送无覆盖丢失
- 恶意注入测试：手工往空间塞未背书条目/伪造数据，客户端必须拒绝
- 回滚测试：服务端发旧 manifest，客户端必须拒绝
- 断网可用：本地功能不受影响，恢复后自动补齐
- macOS / Windows / Linux 三平台构建通过
