# AnimatedCursor

轻量级、跨平台（**Windows / Linux / macOS**）的原生动画光标伴随桌面宠，支持多角色主题、**Cos 中转站**跨角色自由换装、GPU 硬件加速渲染（失败自动平滑回退 CPU）与物理追逐交互，灵感来自 [SpaceX-Vision/CatCursor](https://github.com/SpaceX-Vision/CatCursor)。

## 核心功能

- **多角色桌面伴随主题（8 大内置角色）**：
  - **阿尼亚 · 萌系贴纸 (`anya`，默认)**：Q 版高清贴纸、日系像素风与可选本地 `.ani` 风格（4 帧交替腿奔跑、哇库哇库星眼、`WAKU!` 气泡、「呵」得意笑、捧花生、吓呆、石化、打盹）。
  - **DeepSeek · 大肥鱼鲸鱼娘 (`deepseek`)**：集成 `Alps-Link/deepseek-whale-Desktop-pet` 4 套 Live2D 形象（幼稚小肥鱼 / 小女孩肥鱼 / Q版肥鱼 / 成年肥鱼）、经典贴纸、日系像素双风，以及 **3D 卡通模型（全 360° 硬件蒙皮 Toon + 外扩描边，派生自 `azwosile/DeepSeek-whale-girl-3D`）**。
  - **自定义 3D 模型即拖即用**：将任意 `.glb` / `.vrm` 文件放入 `themes/` 或 `themes/models/` 目录即可自动发现并作为独立桌宠主题运行。
  - **Claude · 琥珀大小姐 (`claude`)**：焦糖橙蓬松卷发、雏菊黑丝带发饰、米白束腰维多利亚裙。
  - **Gemini · 星芒猫娘 (`gemini`)**：蓝紫粉渐变波浪发、双丸子头、四角星水晶发卡、左粉右金异瞳。
  - **Codex · 雪角白龙娘 (`codex`)**：雪白多层次波浪发、分节白龙角、白结流苏、淡紫龙翼鳞尾。
  - **无牙仔 · 夜煞 (`toothless`)**：3D 骨架贴纸猫系飞龙（夜煞 / 光煞 + 电浆球，升级五次曲线速度匹配混合、四足世界空间锁地、4 子步脊椎尾巴惯性与连续滚轮驱动）。
  - **猫猫追红点 (`cat`)**：黑猫 / 橘猫（16 段动作、软摸咕噜、剧烈摇晃转晕、`MEOW!` 气泡、毛线球）。
  - **果冻史莱姆 (`slime`)**：樱花果冻 / 利姆露水蓝 / 抹茶嫩芽（透亮穹顶、浮游微气泡、果冻球）。
- **Cos 中转站（服装 · 头饰 · 尾翼自由混搭）**：
  - 拆分 5 位人形 / Agent 角色的**服装**、**头饰**、**后发**以及特殊身体部位（**鲸鱼大尾巴**、**淡紫龙翼 + 鳞尾**、**星芒蓬松猫尾**）为独立图层，支持跨角色任意组合混搭与隐藏。
  - 为后发、尾巴与双翼提供 **GPU 2D 弹簧链细分网格实时变形**（丝滑 S 型鱼尾、衣摆般流动的发丝、双翼弹性拍动），并自动检测 5 位人形角色眼部区域实现**实时眼球追鼠高光、有机随机眨眼、表情眼睑与腮红脉动**，CPU 与 D3D12 GPU 渲染一致。
  - 所有服装、头饰与特殊部位均可在设置面板下拉菜单与系统托盘子菜单中自由选择或隐藏，支持一键还原原装，换装状态自动持久化并实时生效（支持 Live2D、高清贴纸与像素风格）。
- **丝滑追逐与跟手物理**：
  - 默认**物理追逐模式**：采用解析切线弧测地线避让鼠标焦点、精确圆-矩形可行锚点投影、相对坐标低延迟追随与零旋度径向避障屏障，彻底消除左上角摆动卡滞与边界死锁；按真实限速加速跑动、急停转身、远距离蓄力跳扑，静止后智能归位右下角。
  - 可选**跟手模式**：1:1 紧随鼠标不脱离，支持随方向平滑绕行与跨屏 / 混合 DPI 无缝切换。
- **14 种语义光标自适应**：
  - `主题光点` / `迷你箭头` 模式自动适配输入（`IBeam`）、加载（`Wait`）、手型（`Hand`）、缩放、禁止、帮助等 14 种系统光标形态，也可选择始终保留系统指针（远程桌面兼容）。
- **GPU 硬件加速 & 自动 CPU 回退**：
  - Windows 下默认使用 D3D12 + DirectComposition 无重定向位图透明叠加与硬件加速设置面板，支持动态纹理分块更新、高 DPI 大字体图集自动扩容以及异常/设备丢失时零闪烁平滑回退至 CPU 渲染。
- **可视化设置面板**：
  - 实时角色动画预览与动作触发（开心 / 跳舞 / 拖动道具 / 晕眩）。
  - 支持主题切换、外观变体、**Cos 中转站换装**、位置预设、偏移/缩放/速度、指针模式、60/120 FPS、GPU 加速开关、自动热重载与一键热更新。
  - **Windows**：左键点击托盘图标、右键选择「打开设置面板...」、快捷键 `Ctrl + Alt + S`，或启动参数 `--settings`。
  - **Linux**：快捷键 `Ctrl + Alt + S` 或启动参数 `--settings`。
  - **macOS**：菜单栏「打开设置面板...」或启动参数 `--settings`。
- **热重载、热更新与开机自启**：
  - 自动监听主题目录与外部 `config.ini` 防抖热重载；支持从 `update/` 目录零锁无缝热更新。
  - 支持当前用户开机自启管理（Windows `HKCU\Run`、Linux `systemd --user` + autostart、macOS `LaunchAgent`）。

## 项目结构

```text
src/
├── core/                  # 便携核心引擎（渲染、物理、手势、粒子、配置、热重载、控制器）
├── gpu/                   # 跨平台 GPU 加速后端（D3D12 / Metal / Vulkan 抽象与实现）
├── themes/                # 主题插件（人形角色目录、Cos 中转站拆分合成、无牙仔、猫咪、史莱姆、.ani 驱动）
├── ui/                    # 跨平台设置面板与软件渲染后端
└── platform/              # Windows / Linux / macOS 原生薄壳（叠加窗口、托盘/菜单栏、守护进程）
```

## 构建与运行

### Windows（MSVC + CMake + Ninja）

```powershell
.\build.ps1 -RunTests
.\build-win\AnimatedCursor.exe
```

- 右键系统托盘图标切换主题 / 外观 / 尺寸 / 指针模式 / 刷新率上限 / GPU 加速 / 热重载。
- 双击托盘图标或按 `Ctrl + Alt + P` 暂停并恢复系统指针。
- 异常退出保护：内置 `--guard` 守护进程在主程序意外终止时自动恢复原系统指针；也可手动执行：
  ```powershell
  .\build-win\AnimatedCursor.exe --restore
  ```

### Linux / WSL Ubuntu

Linux 后端动态加载 `libX11.so.6` / `libXfixes.so.3` / `libpng16.so.16`，无需额外 `-dev` 头文件包即可编译：

```bash
make test
./build-linux/AnimatedCursor --self-test
./build-linux/AnimatedCursor --x11-smoke
./packaging/linux/build_deb.sh 1.1.0 build-linux amd64
```

快捷键：`Ctrl + Alt + P` 暂停/恢复，`Ctrl + Alt + T` 切换主题，`Ctrl + Alt + V` 切换变体，`Ctrl + Alt + S` 打开设置面板。也支持 `SIGUSR1`（切主题）和 `SIGUSR2`（暂停/恢复）。

### macOS（Universal2 `.app` / `.dmg`）

```bash
cmake -S . -B build-macos -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
cmake --build build-macos --parallel
./build-macos/core_tests
./packaging/macos/build_dmg.sh 1.1.0 build-macos
```

- 菜单栏图标 (`LSUIElement=true`) 控制主题、变体、尺寸、指针模式与 60/120 FPS 上限。
- 内置远程桌面输入源检测（UU 远程 / ToDesk / RustDesk / TeamViewer / ScreenSharing），检测到远程控制时自动保留系统指针。

## CLI 参数

| 参数 | 说明 |
| --- | --- |
| `--list-themes` | 列出所有已注册主题与变体数量 |
| `--theme <id>` | 启动时指定主题（如 `anya` / `deepseek` / `claude` / `gemini` / `codex` / `cat` / `slime` / `toothless`） |
| `--variant <idx>` | 指定变体索引 |
| `--outfit <id>` | （人形主题）指定 Cos 服装来源角色 ID |
| `--headwear <id>` | （人形主题）指定 Cos 头饰来源角色 ID（`none` 表示摘下头饰） |
| `--appendage <id>` | （人形主题）指定特殊部位（尾巴/翅膀）来源角色 ID（`deepseek` / `codex` / `gemini` / `none`） |
| `--body-type <standard\|chibi\|mini>` | 指定体型比例（默认 `chibi` 幼态小短腿） |
| `--size <small\|medium\|large>` | 指定角色尺寸 |
| `--fps <60\|120>` | 指定帧率上限 |
| `--pointer <dot\|arrow\|system>` | 系统指针模式 |
| `--self-test` | 无头自测全部主题初始化与离屏渲染 |
| `--benchmark` | 运行 360 帧确定性基准测试并输出 `benchmark.txt` |
| `--x11-smoke` | （Linux）在 X11 / WSLg 下验证 32-bit ARGB 穿透叠加窗口 |
| `--settings` | 启动时直接打开设置面板 |
| `--install-service` | 注册为当前用户开机自启服务 |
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

## 许可

[MIT License](LICENSE)。
- `themes/anya/theme.ini` 所引用的外部光标素材版权归原作者 **Moos鼬眠** 所有，请勿商用或二次分发素材本身。
- `themes/agents/deepseek/live2d_*` 派生自开源项目 [Alps-Link/deepseek-whale-Desktop-pet](https://github.com/Alps-Link/deepseek-whale-Desktop-pet)（Q肥鱼：B站 @氵六青，小肥鱼：狐宫静，中肥鱼：B站 @Mao绒绒家园，成年肥鱼：B站 @玹乐喵），遵循 **CC BY-NC-SA 4.0 / CC** 非商业性署名共享许可，完整条款见 [themes/agents/deepseek/LICENSE-Live2D.txt](themes/agents/deepseek/LICENSE-Live2D.txt)。
- `themes/agents/deepseek/model3d/deepseek_whale.glb` 派生自开源项目 [azwosile/DeepSeek-whale-girl-3D](https://github.com/azwosile/DeepSeek-whale-girl-3D)，遵循 **CC BY-NC-SA 4.0** 非商业性署名共享许可，完整条款见 [themes/agents/deepseek/model3d/LICENSE-3D.txt](themes/agents/deepseek/model3d/LICENSE-3D.txt)。
