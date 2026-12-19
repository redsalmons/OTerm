# OTerm 终端文字渲染升级计划

状态：三平台 ARM64 完整应用构建通过。macOS、Windows 视觉效果已确认，Linux 桌面应用已启动，待视觉验收。日期：2026-12-19。

**技术方案 C：各平台原生文字引擎。视觉方向 B：清晰现代型，以 Ghostty 为参考。**

以已确认的 macOS 字形质量、混排和缩放效果为视觉基准，保留各平台原生字体特征。

## 1. 目标与范围

- 终端正文清晰、紧凑但不拥挤；小字号下能区分 `0O`、`1Il|`、标点和运算符。
- 中英文共享基线，保留字形比例与标点留白。单元格决定占位，不决定笔画宽高。
- 字体、字重、缩放或显示器变化后，正文、光标、选区、鼠标命中与输入法位置保持一致。
- 三个平台统一布局规则与验收标准，允许原生字体的笔画和抗锯齿有所不同，不追求逐像素一致。

不改菜单等 GUI 文字，不替换 wxWidgets 或 OpenGL，不改变终端协议、字符占列规则及 SSH、SFTP、分屏业务逻辑。首轮不做编程连字、彩色 Emoji、完整复杂文字塑形或字体打包。

## 2. 现状与验证依据

以下是代码中可确认的行为，不等同于已通过截图证实的视觉根因。实施前先记录基准，每次对比只改变一个主要因素。

| 入口 | 当前行为 | 验证重点 |
|---|---|---|
| `src/GlobalConfig.cpp` | 未配置时读取系统 GUI 字体与字号 | 实际解析到的字体是否等宽，默认值与用户配置能否区分 |
| `src/FontAtlas.cpp` | wxGCDC 绘制黑底白字，再由 RGB 均值生成透明度 | 对比原生覆盖率与现有笔画边缘，排查重复混合 |
| `src/TermGLCanvas.cpp` | 以 `W` 的整数 advance 定列宽，行高增加约 1/6 | 小字号和分数缩放下的字距、行距与末列定位 |
| `src/TermGLCanvas.cpp` | 对部分双宽字形按墨迹高度拉宽并垂直居中 | 比较汉字比例、上下跳动、中文标点位置 |
| `src/VTermManager.cpp` | 主要读取 `chars[0]` | 记录组合字符限制，不能仅靠更换字体后端解决 |

实施前核对工作区中 `src/FontResolver.*`、`src/FontAtlas.h`、`vcpkg.json` 和 `CMakeLists_temp.txt` 的未提交内容。保留现有工作，评估 Linux 可复用部分；不默认启用全平台 FreeType，也不直接覆盖或删除这些文件。

## 3. 架构与接口约定

```text
TermGLCanvas  网格、定位、颜色、光标、绘制
    |
FontAtlas     字形缓存、纹理分配、上传、淘汰
    |
IFontRenderer 字体匹配、度量、回退、栅格化
    +-- CoreTextRenderer     macOS
    +-- DirectWriteRenderer  Windows
    +-- FreeTypeRenderer     Linux
```

`src/font/` 提供 `FontTypes.h`、`IFontRenderer.h` 和对应平台的实现文件。CMake 只编译目标平台的实现，由该实现提供 `CreateFontRenderer()` 工厂，`FontAtlas` 持有 `std::unique_ptr<IFontRenderer>`。平台头文件与原生资源留在实现内部，公共接口不暴露系统类型。过渡期复用现有 wxGCDC 路径，不增加用户可见的引擎切换选项。

| 接口草案 | 约定 |
|---|---|
| `Initialize(const FontConfig&)` | 接收主字体、回退偏好、字号和缩放信息；解析实际字体与样式 |
| `GetFontMetrics() const` | 返回主字体 advance、ascent、descent、leading，统一为终端布局单位 |
| `Rasterize(char32_t, FontStyle)` | 返回单个字符的位图、相对基线的偏移和 advance；空格有 advance，允许无墨迹 |

### 度量与缓存规则

1. 区分配置字号（pt）、终端布局单位和物理像素。核对 `GetTerminalFontSize()`、`GetTerminalScale()` 与原生 API 的转换链，避免 DPI 或缩放重复生效。
2. 以主等宽字体的常规字重确定网格，验证多个 ASCII 字符的 advance。按行列索引计算位置，不逐字累加取整误差。绘制、行列数计算、选区与命中测试使用同一套网格度量。
3. 共用行基线，回退字体按字体度量对齐，不按单个字符的墨迹高度重新居中。双宽字符保留原始比例与左右留白；粗体、斜体不改变占列。
4. 位图尺寸以物理像素计，统一偏移方向和单位后再交给画布。按目标密度栅格化，绘制时将原点对齐物理像素，位图与屏幕像素一对一映射。覆盖率只参与一次透明度混合。
5. 复用现有缓存与 LRU。缓存应区分后端、字体及回退配置、字号、密度、样式和字符。字体或密度变化时重新获取度量与字形；不同分屏不得误用旧纹理。

## 4. 平台选型与初始视觉参数

| 平台 | 字体匹配与栅格化 | 英文首选 | 简体中文回退 | 初始字号 |
|---|---|---|---|---|
| macOS | CoreText + CoreGraphics | Menlo | PingFang SC | 14 pt |
| Windows | DirectWrite | Cascadia Mono / Consolas | Microsoft YaHei | 12 pt |
| Linux | Fontconfig + FreeType | DejaVu Sans Mono | Noto Sans Mono CJK SC | 12 pt |

初始值：Regular、行高 110%（以主字体自然行高为基准）、额外字间距 0、灰度抗锯齿、关闭编程连字。以上是首轮对照参数，不是最终视觉结论。

主字体有字形时优先使用，否则按文字类别、用户回退偏好和系统匹配结果查找字体。真实粗斜体优先。只对未配置项采用新默认值；不能仅凭字体名称与旧默认值相同就覆盖用户选择。

## 5. 分阶段实施

### 阶段 1：macOS 原生字形生成

- [ ] 固定窗口尺寸、主题、字体、字号、缩放和样本文本，记录旧版截图、实际字体、网格度量与行列数。
- [x] 提取公共接口与工厂，分离 `FontAtlas` 内的 wxGCDC 字形生成逻辑。Windows、Linux 暂用原实现。
- [x] 实现 `CoreTextRenderer.mm`：CoreText 解析字体、样式、回退和度量；CoreGraphics 按物理密度生成灰度覆盖率。
- [x] 在实际使用的 CMake 入口按平台加入 Objective-C++ 源文件与 CoreText、CoreGraphics 链接。平台资源由对应实现管理。
- [x] 保留现有 RGBA 上传与 OpenGL 混合方式，先只替换字形来源，使用同字体、同字号对比新旧结果。

**完成条件：** macOS 正常显示 ASCII、中文与四种字形样式，无倒置、裁切或异常透明度；Windows、Linux 不引入 macOS 依赖。保留对照结果，区分引擎变化与后续排版变化。

### 阶段 2：网格、混排与 DPI

- [x] 改用主字体度量确定网格，去除双宽字形拉伸和按墨迹高度垂直居中的逻辑。
- [ ] 统一基线、行高、标点定位及物理像素对齐；同步检查光标、下划线、选区、鼠标命中与输入法候选窗。
- [ ] 应用 macOS 初始默认字体和字号，验证已有配置的加载、保存与重启行为。
- [ ] 验证 1x、2x 显示器切换、连续缩放、隐藏标签恢复、多分屏和窗口调整后的网格与缓存更新。
- [ ] 输出旧版、仅更换后端、完成排版调校三组原尺寸截图，记录参数与遗留差异。

**首轮验收点：** 对照第 6 节检查结果，由用户确认 macOS 的清晰度、字重、密度与中英文协调性。若不满足，先定位差异来自字体、度量、栅格化还是采样，不以额外锐化或拉伸补偿。

### 阶段 3：Windows 与 Linux 原生化

- [x] Windows：实现 DirectWrite 字体匹配、回退、度量与灰度栅格化。
- [x] Linux：用 Fontconfig 匹配字体、FreeType 生成字形。复杂文字塑形按后续需求接入 HarfBuzz。
- [x] 按平台限定 CMake 和 vcpkg 依赖；仅对未配置项启用各自的新默认值。
- [ ] 在 Windows 上验证 100%、125%、150%、200% DPI，在 Linux 上验证普通屏与高 DPI，检查打包产物。
- [ ] 各平台分别通过视觉和交互回归后，移除过渡用 wxGCDC 终端字形生成路径。

### 阶段 4：缓存与纹理优化

- [ ] 核对 OpenGL 上下文、纹理格式、采样通道与混合方式，再选择 `GL_ALPHA` 或 `GL_R8`。
- [ ] 普通字形改用单通道覆盖率，验证行对齐、纹理更新、LRU 淘汰与多分屏资源释放。
- [ ] 同场景对比纹理占用、冷启动、连续日志滚动和多会话表现。相同尺寸下单通道纹理理论节省 75% 存储，不等同于应用总内存下降 75%。

### 阶段 5：设置与特殊字符

- [ ] 扩展 `SettingsDialog` 和 `MonospaceFontDialog`，提供主字体、中文回退、字号、字重、行高、字间距及恢复默认。
- [ ] 预览复用实际终端渲染链路，验证取消、应用、持久化及多语言文案。
- [ ] 对需要跨单元格连续的 Box Drawing、Block Elements 使用几何绘制，在 tmux、htop 中检查边框与进度条接缝。

## 6. 验收清单

### 固定样本

```text
steven@server:~$ ls -lah
-rw-r--r--  1 steven  staff  4096 Dec 19 config.json
0O oO  1Il|  5Ss  8B  `'"  {} [] () <>  != ==  :;,.  -_=+
Mg|jpqy_  ABCDEFGHIJ  0123456789
中文测试：服务器连接成功。地址 192.168.1.100:22
|1234567890|abcdefghij|
|中文混排字|A中B文C123|
Русский текст  日本語  한국어
┌──────────────┐
│ ████████░░░░ │
└──────────────┘
```

使用相同内容分别检查常规、粗体、斜体、粗斜体及下划线。浅色、深色主题均保留原始像素截图，不使用缩放后的图片判断清晰度。

| 项目 | 通过标准 |
|---|---|
| 字形 | 小字号易辨识，升部、降部、负边距和下划线不被截断；无重复拉伸或重影 |
| 网格 | 两行混排样本的竖线对齐；长行末列不漂移；切换字重不改变列数 |
| 回退 | 主字体缺少中文时能匹配已安装字体；标点留白自然，连续汉字不逐字上下跳动 |
| 交互 | 首列、末列、宽字符附近的光标、选择、复制、点击和输入法定位正确 |
| 缩放 | 换屏、缩放往返、恢复隐藏标签后无旧密度字形、错位或意外重复缩放 |
| 兼容 | 本地与 SSH 终端、多分屏、持续滚动均正常；已有显式配置不被重置 |
| 性能 | 固定日志和分屏数量，对比同机基线，记录首次显示耗时、滚动帧耗时及内存变化，调查明显回退 |

每阶段记录平台、系统版本、构建版本、实际字体、字号、DPI、截图、测试结果与未验证项。未取得对应平台实测结果时标记“待验证”，不以其他平台构建通过替代。

## 7. 首轮验证记录

2026-12-19，macOS arm64（Darwin 25.5.0），OceanTerm 1.0.8 Debug。改动前后均通过主 CMake 入口构建。macOS 缺省值改为 Menlo 14 pt；已有非空字体和非零字号优先，不自动迁移旧配置。

| Menlo 14 pt 离屏样本 | 列宽 | 自然高度 | 基线 | 行高 |
|---|---:|---:|---:|---:|
| wxGCDC，1x / 2x | 9 | 17 | 13 | 19 |
| CoreText，1x / 2x | 8.42871 | 17 | 13 | 19 |

本机 `build_mac/text-render/` 下的 `sample-{0,1,2}-{1,2}x.png` 分别为 wxGCDC 旧布局、CoreText 旧布局、CoreText 新布局的离屏合成图。仅用于字形和排版比较，不是实际窗口截图，不随源码提交。

可在仓库根目录运行独立字形测试，检查 8、14、24、72 pt 在两种密度下的度量、空格、四种样式、降部和多语言回退：

```sh
clang++ -std=c++20 -O2 -fobjc-arc -Isrc tests/macos/CoreTextRendererProbe.cpp \
  src/font/CoreTextRenderer.mm -framework AppKit -framework CoreText \
  -framework CoreGraphics -o build_mac/text-render/font-probe
build_mac/text-render/font-probe
```

待验证：实际 OpenGL 窗口截图、配置保存与重启、换屏、缩放、隐藏标签、多分屏、光标与选区、输入法、持续滚动性能。过渡用 wxGCDC 后端已在 macOS 独立编译并生成样本，Windows 和 Linux 仍需原生构建与实测。

## 8. 阶段 3 验证记录

macOS 窗口的实际文字效果已由用户确认。接入另外两个后端后，macOS arm64 Debug 再次构建成功，CoreText 字形测试通过。其余交互和性能项目按第 6 节继续验收。

Windows 和 Linux 在布局入口将字号按 `pt × 96 / 72 × DPI 比例` 转为设备像素，后端不重复缩放。12 pt 对应 16、20、24、32 px。`tests/PixelFontProbe.cpp` 覆盖四档像素大小、切回初始尺寸、空格、四种样式、降部与中文回退。运行时须安装中文字体。

Linux（安装开发依赖和 `fonts-noto-cjk` 后）：

```sh
c++ -std=c++20 -O2 -Isrc tests/PixelFontProbe.cpp src/font/FreeTypeRenderer.cpp \
  $(pkg-config --cflags --libs freetype2 fontconfig) -o pixel-font-probe
./pixel-font-probe
```

Windows（Visual Studio 开发者命令提示符，Windows 8.1 或更高版本的 DirectWrite 2）：

```bat
cl /std:c++20 /EHsc /utf-8 /Isrc tests\PixelFontProbe.cpp src\font\DirectWriteRenderer.cpp /Fe:pixel-font-probe.exe /link dwrite.lib user32.lib
pixel-font-probe.exe
```

FreeType 后端在 macOS 上独立运行及 UBSan 检查通过。测试机没有 DejaVu Sans Mono，Fontconfig 选用 Andale Mono，四档列宽分别为 9.60、12.00、14.40、19.20 px，切回后为 9.60 px。这不是 Linux 原生窗口的测试结果。

### ARM64 原生验证

- Windows 11：MSVC 19.44 + Ninja，DirectWrite 独立测试通过，用户确认完整应用视觉效果。正式补齐 `wx::html` 后，在新目录重新构建成功，不再手工指定 HTML 库文件。
- Ubuntu 26.04：GCC 15.2 + wxGTK 3.2.9，FreeType 独立测试通过。完整应用在 GNOME Wayland 桌面启动，日志确认 DejaVu Sans Mono 16 px，网格为 9.63281 × 21。测试依赖解包在独立构建目录，不是系统安装；当前二进制运行时需要保留该目录。
- macOS：共享头文件和窗口平台分支调整后，arm64 Debug 重新构建通过。
- 待验收：Linux 实际显示效果，以及各平台真实换屏、输入法、持续滚动与打包产物。独立测试中的像素尺寸变化不等于实际换屏。
