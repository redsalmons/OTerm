# OTerm 分屏架构重构计划

技术设计参考稿 · 2026-12-19

本文描述稳定分屏架构的目标和实施边界。阶段划分不代表固定排期，各阶段应根据用户验收和实际风险调整。

## 一、目标

- 任意具有终端会话的面板都可以继续水平或垂直切分。
- 不在程序中限制分屏数量、方向和嵌套层级。
- 支持拖动分隔条调整比例，支持多终端同时进行输入和输出。
- 创建、关闭、拖动和切换面板时保持 SSH、本地 Shell、SFTP、输入法和终端状态正确。
- 任意嵌套布局都能关闭和恢复，保留未关闭的终端子树。
- 为每个面板提供稳定身份，为未来的 Workspace、Live Share、Time Machine 和批量操作建立基础。
- 保持 macOS、Windows 和 Linux 一致的交互行为，同时允许平台使用各自的原生窗口机制。
- 实际限制来自设备资源和可用显示空间，不来自人为数量限制。

## 二、非目标

- 不重新实现终端渲染器、libvterm、SSH、SFTP 或文件传输。
- 不把单个标签页拆分成多个顶层窗口。
- 不强制在窗口不足时继续创建不可用分屏。
- 不在基础布局中新增编辑器、监控或协作功能。
- 不以 `Hide()` 代替会话结束和窗口销毁。
- 不强制实现无限物理显示面积。显示空间有限时提供面板缩放、可用空间重分配或合理提示。

## 三、目标架构

采用组合模式，将逻辑分屏树、窗口布局和终端生命周期分层。

```text
AppWindow
    │
    └── wxSimplebook                 # 只管理标签页，不参与嵌套分屏
          │
          └── SplitHost              # 每个标签页永久固定，始终存在
                │
                └── SplitRoot        # 当前可见的单个面板或根 SplitContainer
                      │
                      ├── TerminalPane
                      │     ├── TermGLCanvas
                      │     └── ITerminalContainer (Local/SSH)
                      │
                      └── SplitContainer
                            ├── TerminalPane
                            └── SplitContainer
                                  ├── TerminalPane
                                  └── TerminalPane
```

### 核心数据模型

`SplitTree` 是布局的权威数据，`SplitNode` 的父树只表达窗口关系。

```cpp
struct SplitNode {
    SplitNode* parent;                    // 非拥有型父节点
    std::unique_ptr<SplitNode> first;
    std::unique_ptr<SplitNode> second;
    SplitDirection direction;             // Horizontal / Vertical
    PaneId paneId;                        // 稳定面板身份
    double ratio;                         // 分屏比例
    bool IsLeaf() const;
};
```

示意图：

```text
                ┌── SplitTree ──┐
                │               │
                │    Vertical   │ ratio
                │     /   \     │
                │    A     H    │
                │       /   \   │
                │      B     V  │
                │          / \  │
                │         C   H │
                │           / \ │
                │          D   E│
                └───────────────┘

                     Screen
┌──────────────────────────┬──────────────────────┐
│                          │           B          │
│            A             ├──────────┬───────────┤
│                          │    C     │           │
│                          │          ├───────────┤
│                          │    D     │     E     │
└──────────────────────────┴──────────┴───────────┘
```

## 四、职责边界

| 类 | 负责 | 不负责 |
|---|---|---|
| `SplitHost` | 固定标签页根窗口，接受单一内容 | 遍历树、管理终端 |
| `SplitTree` | 树查找、切分、合并、序列化结构 | 操作 wxWidget 窗口 |
| `SplitNode` | 保存结构、方向、比例和稳定 PaneId | 创建或销毁控件 |
| `SplitManager` | 协调业务请求、创建面板、关闭会话、维护焦点 | 递归布局、notebook 页面替换 |
| `SplitContainer` | 两个子窗口、分隔条、拖动比例 | 子树遍历、终端业务 |
| `TerminalPane` / `TerminalPanel` | 单个终端会话、输入、UI 更新 | 寻找父分屏器、重构布局 |
| `TermGLCanvas` | 终端文字绘制、选区、输入 | 决定整棵分屏树如何变化 |
| `ConnectInfo` | 标签页名称、设备和关联信息 | 管理分屏树窗口 |
| `CustomTitleBar` | 标签 UI、页面选择和关闭 | 分屏内部布局 |
| `wxSimplebook` | 标签页容器 | 嵌套窗口分屏 |

`SplitHost` 始终作为 `wxSimplebook` 的页面存在。无论内部是一个终端还是任意深度的分屏树，页面指针不变，标签 UI、关闭页、拖拽页和标题栏不需要感知分屏细节。

## 五、分屏树操作

### 新建切分

对 `Leaf(A)` 执行切分：

```text
A                     Branch(ratio)
      ──────►       /              \
                    A(new location) B
```

UI 层操作：创建 B，将当前 A 和 B 放进一个新的 `SplitContainer`，由 `SplitContainer` 替换 A 在父容器中的位置。

### 关闭叶子

```text
Branch                    Branch
  /    \                    /    \
 A      Branch       →     A      C
          /   \
         B     C
```

先关闭 B 的会话，将 C 移到父节点所在位置，销毁 B 的窗口与无用的 Branch 容器，最后更新树和焦点。A 和 C 其他子树不能重建，不能因为关闭一个面板而重新初始化所有渲染资源。

### 任意嵌套

父分支新增一个分支仅替换目标叶子；关闭中间叶子时以它的兄弟子树直接替换父分支。父容器仅接到一个直接子窗口，无需知道子树的完整内部结构。

## 六、稳定 PaneId 与标签页身份

每个 `TerminalPane` 创建时获得不可变的 `PaneId`，可以用于：

- 恢复焦点。
- Workspace 布局序列化。
- 指定终端共享。
- 指定会话录制。
- 批量输入目标选择。
- 标签页与终端会话的关联。

标签页自身使用独立的 `TabId`，不要因为窗口重挂载、标题变化或内部布局变化把某个 `wxWindow*` 当作长期身份。

## 七、布局约束

分屏逻辑层递归提供子树最小尺寸：

```text
Leaf.minWidth  = TerminalPane minimum
Leaf.minHeight = TerminalPane minimum

Vertical.minWidth  = left.minWidth + sashWidth + right.minWidth
Vertical.minHeight = max(left.minHeight, right.minHeight)

Horizontal.minWidth  = max(top.minWidth, bottom.minWidth)
Horizontal.minHeight = top.minHeight + sashHeight + bottom.minHeight
```

分隔条拖动时更新所在 `SplitNode` 的比例。上层窗口尺寸变化时按节点比例重新布局，当前子树约束不足时才考虑压缩、调整其他分隔条或面板缩放。

`PaneId`、比例和结构保持独立，不依赖某次实际像素位置作为业务状态。

## 八、窗口和渲染生命周期

明确三种生命周期：

| 对象 | 所有权 | 结束动作 |
|---|---|---|
| `SplitNode` | 所属 `SplitTree` | 树删除节点 |
| `TerminalPane` | wxWidgets 父窗口 | `StopTerminal()`、断开回调、销毁窗口 |
| `TermGLCanvas` | 所在 `TerminalPane` | 销毁 Canvas 及其图形资源 |
| `SplitContainer` | wxWidgets 父窗口 | 移出有效子窗口后销毁 |
| `SplitHost` | `wxSimplebook` | 标签页关闭时销毁 |

面板首次 `Reparent()` 时，不应默认销毁或重建 OpenGL Context。只在平台确实需要重建原生 drawable 时调用平台专用逻辑；新增面板正常初始化即可。隐藏、移动和重排分屏不关闭终端会话。

## 九、关闭行为

分屏内部关闭仅处理被点选的面板。若兄弟节点也是分支，保留整个兄弟子树，并将它直接移动到目标面板的父位置。

标签页关闭不是分屏合并，而是关闭整棵分屏树：

- 遍历所有 `TerminalPane`。
- 停止每个会话的输入输出和后台任务。
- 断开 EventProxy/UI Handler。
- 销毁全部窗口和分屏容器。
- 通知标题栏移除该标签。

## 十、兼容与迁移

迁移目标状态只允许存在一套有效分屏实现。

旧实现文件 `InfiniteSplitter`、`RootPanel`、`SplitterPanel` 以及 `TerminalPanel` 中基于 `InfiniteSplitter` 的关闭和分屏代码，在所有调用方迁移到新 SplitCore 后从构建源列表删除。如果仍有调用方，不删除对应实现；不能通过隐藏报错来保留两套分屏路径。

`SplitTree::SplitNode` 不得长期保留 TODO 空实现。树操作要么迁移到 `SplitTree`，要么明确收敛到 `SplitManager`，不能让“逻辑树”和“实际操作”继续分裂。

## 十一、阶段与验收

### Phase A｜分屏核心

- 固定 `SplitHost`，`wxSimplebook` 页面不随内部结构变化。
- `SplitTree` 可独立完成任意节点切分、合并和稳定 PaneId 管理。
- `SplitManager` 只协调创建与关闭，取消整树 UI 重建。
- `SplitContainer` 处理直接子窗口和分隔条。
- 移除旧 `InfiniteSplitter`/`RootPanel` 分屏路径。
- 不改变终端协议、字体渲染、快捷键、SFTP、标题栏外观。
- 关闭面板后终端对象真正销毁，未关闭面板不重复初始化 GL。

### Phase B｜布局能力

- 递归最小尺寸。
- 比例持久保存在树节点中。
- 面板空间不足时合理分配上层空间或启用 Pane Zoom。
- 多标签各自独立维护布局。
- 面板可嵌套到设备和窗口资源允许的实际上限。
- 不使用固定 60 px 边界推断子树需求。

### Phase C｜后续功能接口

- Workspace 使用树、方向、比例和 PaneId 序列化。
- Live Share 可以直接定位某个 PaneId。
- Time Machine 绑定 PaneId 和会话，而不是绑定窗口指针。
- Batch Operations 使用稳定目标列表，不依赖当前 UI 树位置。

## 十二、测试要求

| 范围 | 测试 |
|---|---|
| 树逻辑 | 随机切分与关闭，验证父子关系、兄弟提升、比例和 PaneId 稳定 |
| 生命周期 | 连续切分/关闭后，Canvas 创建与销毁数量匹配，剩余会话继续工作 |
| UI 局部更新 | 关闭嵌套叶子不 Reparent 无关终端，不重建无关 GL Context |
| 极限布局 | 深度嵌套、横纵混合、窗口缩放、拖动分隔条，无负尺寸 |
| 多标签 | 标签切换、关闭、重命名、拖动时布局保持独立 |
| 会话 | 本地 shell、SSH、SFTP、分屏中输入、复制、文件传输、关闭和恢复均正常 |
| 跨平台 | macOS、Windows、Linux ARM64 同一模型通过实际窗口验收 |

## 十三、风险

- 会话关闭必须先停止容器和事件回调，再销毁窗口；顺序错误会导致后台事件使用已删除对象。
- 隐藏窗口不等于释放资源；旧 `Reparent + Hide` 路径需要真正删除。
- `shared_ptr` 空 deleter 会掩盖所有权问题。面板窗口仍应由 wx 父子关系管理，树只使用非拥有型引用或约定引用。
- 递归深度受栈和资源限制，产品不承诺不受限制的资源消耗，需要设置诊断上限并记录异常布局。
- 过小的面板可能仍能容纳窗口但无法展示可用终端。应通过 Pane Zoom、窗口扩展或明确的布局约束解决，不隐藏可用性失败。
