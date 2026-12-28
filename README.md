# AnimatedCursor

轻量级、跨平台（**Windows / Linux / macOS**）的原生 **C++20 动画光标伴随内核 + N 主题插件系统**，灵感来自 [SpaceX-Vision/CatCursor](https://github.com/SpaceX-Vision/CatCursor)。

核心渲染引擎与物理系统完全零依赖（内置 `Canvas2D` 预乘 BGRA 抗锯齿矢量 + Sprite 双线性渲染器 + PNG 编码器），确保 **Windows / Linux / macOS 三端像素级与物理级一致**。

## 核心架构

```text
src/
├── core/                  # 100% 纯 C++20 便携内核（零 OS GUI 依赖）
│   ├── canvas2d.*         # 预乘 BGRA 抗锯齿矢量/位图渲染（Path2D、渐变、裁剪栈、描边）+ FNV-1a 像素哈希 + PNG 导出
│   ├── chase_physics.*    # 专用鼠标追逐物理状态机（限速、加速跑动、急停转身、跟不上时跳扑抛物线、常态归位右下角）
│   ├── cursor_sprites.*   # 14 种系统语义光标形态绘制（光点/迷你箭头/输入/加载/手型/缩放/禁止/帮助等）
│   ├── hot_reload.*       # 主题目录与外部 config.ini 防抖热重载监听器
│   ├── sdf_rig.*          # 3D 骨架平滑最小 SDF + Marching Squares + 白边贴纸/阴影/轮廓线/漫画贴纸特效
│   ├── gesture_tracker.h  # 软摸（咕噜）与剧烈摇晃（转晕）手势识别
│   ├── ani_loader.*       # RIFF/ACON .ani/.cur 解析器（自动剥离左上角原光标角标 + 统一底边中心锚点）
│   ├── math_utils.h       # 二阶阻尼弹簧 Spring1D/2D、缓动、RNG
│   ├── particle_system.*  # 动漫粒子 VFX（星芒/爱心/汗滴/震惊线/Zzz/迷你花生/水滴/点击波纹）
│   ├── config_store.*     # 跨平台 INI 配置持久化
│   ├── theme_registry.*   # 主题发现与热重载
│   └── app_controller.*   # 共享控制器、自适应 FPS、自测与基准测试
├── themes/                # N 个主题动画实现（同样纯 C++20）
│   ├── ani_anime/         # 通用 .ani 动漫伴随主题驱动（外部主题包）
│   ├── anya/              # Moos鼬眠 Q 版阿尼亚白边贴纸丝滑版 + 可选 .ani 像素风格
│   ├── toothless/         # 基于 SdfRigEngine 的 3D 骨架贴纸猫系飞龙（夜煞 / 光煞 + 电浆球）
│   ├── cat/               # 对齐 CatCursor 的 3D SDF 贴纸小猫（含 cat_clips.* / cat_pose.h + 毛线球）
│   └── slime/             # 原神 / 利姆露 / 冒险岛透亮果冻审美史莱姆（樱花/水蓝/抹茶 + 果冻球）
└── platform/              # 三个原生平台薄壳
    ├── win32/             # Win32 UpdateLayeredWindow + WM_INPUT + 托盘 + 崩溃守护进程恢复系统指针
    ├── linux/             # dlopen 动态加载 X11/XFixes/libpng（无需 -dev 包即可编译）+ 32位 ARGB 穿透窗
    └── macos/             # AppKit NSStatusBar + NSPanel/CGImage + 远程桌面（UU/ToDesk等）自动兼容
```

## 内置主题

1. **阿尼亚 · 萌系贴纸 (`anya`，默认)**：参考 **Moos鼬眠** Q 版画风的白边贴纸（`#F6F6F3`）丝滑版，同时保留可选本地 `.ani` 像素风格变体（通过 [themes/anya/theme.ini](themes/anya/theme.ini) 动态读取 `K:/MouseCursor/ania/阿尼亚+拓展`，仓库不包含版权素材）。
   - 6 套外观变体：`灵动伊甸校服` / `灵动萌猫兽耳` / `灵动居家便服` + 可选 `像素经典 (.ani 风格)` / `像素兽耳 (.ani 风格)` / `像素校服 (.ani 风格)`
   - 动画与表情：`WAKU!` 气泡与粉红心灵感应光环、「呵」得意笑、华夫纹花生鼓腮帮与独立花生道具、震惊环绕星芒与侧边汗滴、石化灰化、打盹睡觉泡泡与 `Zzz`。
2. **无牙仔 · 夜煞 (`toothless`)**：`夜煞 · 无牙仔 (红尾翼)` / `光煞 · 白夜煞`。
   - 基于 `SdfRigEngine` 的 3D 骨架贴纸猫系飞龙：4 片后掠耳翼、扇形蝙蝠龙翼、14 段柔性龙尾与标志性红色左义尾翼（带白色纹样）、圆瞳↔竖瞳切换、电浆吐息、名场面跳舞（音符与爱心），以及 3D 旋转紫青电浆球。
3. **猫猫追红点 (`cat`)**：`黑猫` / `橘猫`。
   - 对齐 `SpaceX-Vision/CatCursor`：16 段动作、3D 骨架平滑最小 SDF + Marching Squares 与白边贴纸描边、橘猫 3D 表面投影虎斑与额头 `M` 字纹、软摸咕噜、剧烈摇晃转晕（`spinFall` + 3D 环绕星星）、`MEOW!` 气泡，以及 3D 旋转金色毛线球。
4. **果冻史莱姆 (`slime`)**：`樱花果冻` / `利姆露水蓝` / `抹茶嫩芽`。
   - 融合原神 / 利姆露 / 冒险岛透亮果冻审美的白边贴纸穹顶：三段通透渐变、底部焦散光弧、浮游微气泡、樱花/水滴/嫩芽顶饰、打盹泡泡与 `Zzz`，以及晶莹水滴果冻球。

## 设置面板（跨平台 Dear ImGui）与智能右下归位

- 默认采用**智能方向追逐 + 常态归位右下角**物理系统（`offsetX = 0 px, offsetY = 0 px`）：鼠标移动时角色按真实限速加速跑动，远距离追不上时自动蓄力跳扑，静止后自然回到右下角并避让屏幕边缘。
- `主题光点` / `迷你箭头` 模式会自动适配全部 14 种系统指针语义形态（输入 `IBeam`、加载 `Wait`、手型 `Hand`、四向/双向缩放、禁止 `No`、帮助 `Help` 等）。
- 支持**主题/配置防抖热重载**、`update/` 目录**零锁无缝热更新**以及**开机自启服务注册**（Windows `HKCU\Run`、Linux `systemd --user` + autostart、macOS `LaunchAgent`）。
- 内置零依赖纯 CPU **Dear ImGui v1.93.2** 设置面板（[src/ui/](src/ui)），三端共享且内嵌实时角色动画预览与动作触发按钮（开心 / 跳舞 / 拖动道具 / 晕眩）：
  - **Windows**：左键点击托盘图标、右键选择「打开设置面板 (ImGui)...」、快捷键 `Ctrl + Alt + S`，或启动参数 `--settings`。
  - **Linux**：快捷键 `Ctrl + Alt + S` 或启动参数 `--settings`。
  - **macOS**：菜单栏「打开设置面板 (ImGui)...」或启动参数 `--settings`。
- 可实时调节：主题切换、外观变体、位置预设（`贴身追逐 (推荐)` / `右下中距` / `右下远距` / `左下远距`）、`Offset X/Y`、缩放比例、系统指针模式、60/120 FPS、`.ani` 角标自动去除、暂停/恢复与恢复默认。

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
| `--settings` | 启动时直接打开 Dear ImGui 设置面板 |
| `--install-service` | 注册为当前用户开机自启服务（`HKCU\Run` / `systemd --user` / `LaunchAgent`） |
| `--uninstall-service` | 取消开机自启服务注册 |
| `--service-status` | 查询开机自启服务状态 |
| `--update-from <path>` | 从新版本可执行文件或目录触发零锁热更新并自动重启 |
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
