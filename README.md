# AnimatedCursor

轻量级、跨平台（**Windows / Linux / macOS**）的原生 **C++20 动画光标伴随内核 + N 主题插件系统**，灵感来自 [SpaceX-Vision/CatCursor](https://github.com/SpaceX-Vision/CatCursor)。

核心渲染引擎与物理系统完全零依赖（内置 `Canvas2D` 预乘 BGRA 抗锯齿矢量 + Sprite 双线性渲染器 + PNG 编码器），确保 **Windows / Linux / macOS 三端像素级与物理级一致**。

## 核心架构

```text
src/
├── core/                  # 100% 纯 C++20 便携内核（零 OS GUI 依赖）
│   ├── canvas2d.*         # 预乘 BGRA 抗锯齿矢量/位图渲染 + FNV-1a 像素哈希 + 纯 C++ PNG 导出
│   ├── ani_loader.*       # RIFF/ACON .ani/.cur 解析器（自动剥离左上角原光标角标 + 统一底边中心锚点）
│   ├── math_utils.h       # 二阶阻尼弹簧 Spring1D/2D、缓动、RNG
│   ├── particle_system.*  # 动漫粒子 VFX（星芒/爱心/汗滴/震惊线/Zzz/迷你花生/水滴/点击波纹）
│   ├── config_store.*     # 跨平台 INI 配置持久化
│   ├── theme_registry.*   # 主题发现与热重载
│   └── app_controller.*   # 共享控制器、自适应 FPS、自测与基准测试
├── themes/                # N 个主题动画实现（同样纯 C++20）
│   ├── ani_anime/         # 通用 .ani 动漫伴随主题驱动（默认用于阿尼亚）
│   ├── cat/               # 致敬 CatCursor 的 120 FPS 矢量小猫（黑猫 / 橘猫 + 毛线球）
│   └── slime/             # 软弹果冻物理史莱姆（樱花粉 / 薄荷蓝 / 抹茶绿 + 果冻球）
└── platform/              # 三个原生平台薄壳
    ├── win32/             # Win32 UpdateLayeredWindow + WM_INPUT + 托盘 + 崩溃守护进程恢复系统指针
    ├── linux/             # dlopen 动态加载 X11/XFixes/libpng（无需 -dev 包即可编译）+ 32位 ARGB 穿透窗
    └── macos/             # AppKit NSStatusBar + NSPanel/CGImage + 远程桌面（UU/ToDesk等）自动兼容
```

## 内置主题

1. **阿尼亚 · 丝滑动漫 (`anya`)**：通过 `themes/anya/theme.ini` 动态读取本地 `K:/MouseCursor/ania/阿尼亚+拓展`（**仓库不包含任何第三方版权 `.ani` 素材**；如素材目录不存在，会自动回退至内置程序化 Q 版阿尼亚）。
   - 3 套外观变体：`经典阿尼亚` / `兽耳阿尼亚` / `校服阿尼亚`
   - 丝滑物理：二阶弹簧跟随、奔跑小跳、速度倾斜、高速残影、丝滑转身翻转、Q 弹挤压拉伸
   - 互动：左键开心星芒与爱心连击、右键/中键得意闪烁、滚轮 360° 翻滚撒迷你花生、拖动举起独立**金色花生**（松手带速度与重力抛飞渐隐）、快速左右晃动晕眩转星、悬停语义光标联动（Windows）、闲置 4.5s 自动飘 `Zzz` 并降帧省电。
2. **猫猫追红点 (`cat`)**：`黑猫` / `橘猫`，摆尾、拍爪、滚翻、打盹与独立滚落金色毛线球。
3. **软弹史莱姆 (`slime`)**：`樱花粉` / `薄荷蓝` / `抹茶绿`，果冻剪切/挤压变形、笑眼、水滴飞溅与果冻球。

## 构建与运行

### Windows（MSVC + CMake + Ninja）

```powershell
.\build.ps1 -RunTests
.\build-win\AnimatedCursor.exe
```

- 右键系统托盘图标切换主题 / 外观 / 尺寸 / 指针模式 / 刷新率上限（60 / 120 FPS）/ 自动去除原光标角标 / 热重载主题目录。
- 双击托盘图标或按 `Ctrl + Alt + P` 暂停并恢复系统指针。
- 异常退出保护：内置 `--guard` 守护进程在主程序意外终止时自动调用 `SPI_SETCURSORS` 恢复原指针；也可手动执行：
  ```powershell
  .\build-win\AnimatedCursor.exe --restore
  ```

### Linux / WSL Ubuntu（零额外依赖）

Linux 后端通过 `dlopen` 动态加载 `libX11.so.6` / `libXfixes.so.3` / `libpng16.so.16`，即使不安装 `-dev` 头文件包也可直接用 `g++` + `make` 编译：

```bash
make test
./build-linux/AnimatedCursor --self-test
./build-linux/AnimatedCursor --x11-smoke    # 在 X11 / WSLg 环境下验证 32-bit ARGB 穿透窗
./packaging/linux/build_deb.sh 1.0.0 build-linux amd64
```

快捷键：`Ctrl + Alt + P` 暂停/恢复，`Ctrl + Alt + T` 切换主题，`Ctrl + Alt + V` 切换变体。也支持 `SIGUSR1`（切主题）和 `SIGUSR2`（暂停/恢复）。

### macOS（Universal2 `.app` / `.dmg`）

```bash
cmake -S . -B build-macos -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
cmake --build build-macos --parallel
./build-macos/core_tests
./packaging/macos/build_dmg.sh 1.0.0 build-macos
```

- 菜单栏图标 (`LSUIElement=true`) 控制主题、变体、尺寸、指针模式与 60/120 FPS 上限。
- 内置远程桌面输入源检测（UU 远程 / ToDesk / RustDesk / TeamViewer / ScreenSharing），检测到远程控制时自动保留系统指针。

## CLI 参数

| 参数 | 说明 |
| --- | --- |
| `--list-themes` | 列出所有已注册主题与变体数量 |
| `--theme <id>` | 启动时指定主题（如 `anya` / `cat` / `slime`） |
| `--variant <idx>` | 指定变体索引 |
| `--size <small\|medium\|large>` | 指定角色尺寸 |
| `--fps <60\|120>` | 指定帧率上限 |
| `--pointer <dot\|arrow\|system>` | 系统指针模式 |
| `--self-test` | 无头自测全部主题初始化与离屏渲染（CI 友好） |
| `--benchmark` | 运行 360 帧确定性基准测试并输出 `benchmark.txt` 与最终像素哈希 |
| `--x11-smoke` | （Linux）在 X11 / WSLg 下验证 32-bit ARGB 穿透叠加窗口 |
| `--restore` | 立即恢复系统默认指针方案 |

## 添加自定义 `.ani` 主题

只需在以下任一目录新建 `themes/<你的主题>/theme.ini`（无需重编译）：
- Windows: `%LOCALAPPDATA%\AnimatedCursor\themes\` 或可执行文件旁 `themes\`
- Linux: `~/.config/animated-cursor/themes/` 或 `/usr/share/animated-cursor/themes/`
- macOS: `~/Library/Application Support/AnimatedCursor/themes/` 或 `.app/Contents/Resources/themes/`

参考 [themes/anya/theme.ini](themes/anya/theme.ini) 填写 `asset_root`、`[variants]` 与 `[clips]`，在托盘菜单点击「重新加载主题目录」即可生效。也可用环境变量 `ANIMATED_CURSOR_ANYA_DIR` 指定阿尼亚素材路径。

## GitHub Actions 三端发布流水线

推送至 `main` 或发起 PR 会自动编译并运行 Windows / Linux / macOS 三端单元测试、自测和基准测试；推送 `v*` 标签（如 `git tag v1.0.0 && git push --tags`）会自动生成并发布包含 `SHA256SUMS.txt` 的 Release：
- Windows: `AnimatedCursor-Windows-x64.zip` + NSIS 安装包 `.exe`
- Linux: `AnimatedCursor-Linux-x64.deb` + `.tar.gz`
- macOS: `AnimatedCursor-macOS-universal.dmg` + `.zip`

## 许可

[MIT License](LICENSE)。`themes/anya/theme.ini` 所引用的外部光标素材版权归原作者 **Moos鼬眠** 所有，请勿商用或二次分发素材本身。
