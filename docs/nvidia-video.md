# wiliwili Windows x64 · NVIDIA 视频增强

## 直接使用

解压整个发布包，在同一目录保留 `wiliwili.exe` 和 `libmpv-2.dll`。双击 `wiliwili.exe` 正常看视频。请保留随包提供的 mpv 0.41.0-4，旧客户端的 DLL 可能缺少所需的 D3D11 渲染接口。

专版默认开启 RTX 视频超分、光流补帧和硬件解码，关闭低画质解码。正常启动沿用个人配置，已保存的选项优先。无需安装 CUDA，不会编辑 `mpv.conf` 或修改系统显卡设置。

## 补帧与超分

在 **播放页 → 齿轮 → 补帧与超分** 或 **设置 → 播放设置 → 补帧与超分** 中调整。两处共用同一组设置。打开 NVIDIA 光流补帧后选择目标帧率。可以单独打开或关闭 RTX 视频超分和补帧，两个开关都关闭时使用原来的渲染路径。

| 补帧目标帧率 | 30 fps 片源 | 60 fps 片源 |
| --- | --- | --- |
| 60 FPS | 每对原帧补 1 帧 | 使用原始帧率 |
| 120 FPS（默认） | 每对补 3 帧 | 每对补 1 帧 |
| 144 FPS | 每对补 3 或 4 帧 | 每对补 1 或 2 帧 |

表格说明正常速度、渲染预算充足时的调度目标。实际表现取决于屏幕刷新率、GPU 负载和直播稳定性。切换档位无需重连。若 wiliwili 使用低于目标的固定限帧，播放补帧视频期间会暂时提高程序上限，暂停或结束后恢复。垂直同步和系统刷新率沿用原设置。要看到完整的 144 帧，显示器也需要运行在 144 Hz 或更高刷新率。
## 直播画面锐化

打开 RTX 视频超分后，在同一组内调整 **超分后锐化强度**。它对使用超分路径的 SDR 直播和点播都有效。
- **0%** 保留驱动输出，关闭额外锐化。**25%** 适合已经做过锐化的片源。
- **50%** 是默认值。**75%** 可以增强偏软的游戏界面和小字。**100%** 可能让发丝、压缩块和笔画过硬。
- 播放器在超分后调整亮度细节，平坦区域和高反差边缘会减弱处理。弹幕和播放控件在这之后绘制。切换档位复用已有画面，无需重连直播或重新初始化光流。

## 怎么看出增强正在生效

1. 在 NVIDIA App 的 **系统 → 视频** 中启用 **超分辨率** 和屏幕指示器。双显卡设备应让 Windows 为 `wiliwili.exe` 选择高性能 NVIDIA GPU。
2. 先运行包内的 `RTX-Demo.cmd`，或用播放器打开一段 720p SDR 视频并放大观看。观察**视频区域右上角**。驱动实际启用增强并显示指示器时，会在这里绘制 `RTX VSR`。详情页的小窗也可以显示。播放器控制栏或弹幕可能暂时遮住它。
3. 正常播放时默认按 **F1** 查看视频详情中的硬件解码一行。若看不到标志，先看下表，再检查 NVIDIA App 的活动状态。诊断时可以暂时停用已有的锐化和放大着色器。

| 画面或 F1 状态 | 含义 |
| --- | --- |
| 视频右上角的 `RTX VSR` | NVIDIA 驱动绘制的屏幕指示器，应用不会模拟此标志。 |
| `VSR requested 1080->2160p` | D3D11 已接受请求并处理这一帧。数字是送入视频处理器和输出画面的高度，激活情况以驱动为准。 |
| `Sharp 50%` | 播放器正在使用 50% 的额外锐化强度。0% 时不显示此项。 |
| `NVOF 120 +900` | 目标是每秒 120 帧，已累计提交 900 次光流合成。切镜时使用原画的保护帧也计入。 |
| `out 1200` | 累计送出的原帧与中间帧总数。排除单纯的界面重复绘制。比较两个采样点的差值来估算视频输出速率。 |
| `standby` / `unavailable` | 正在等待合适的播放条件，或设备和驱动当前无法提供该功能。 |
| `HDR bypass` | PQ、HLG 片源沿用原始渲染路径，避免错误的 SDR 色彩转换。 |

## 演示和性能测试

`RTX-Demo.cmd` 播放本地的合成 H.264 视频，约 15 秒后自动退出。每三秒重复同一段运动画面，依次展示原画、请求超分、请求超分和插帧、带边距的小窗、半宽小窗。在默认 1280×720 窗口下，最后一段正好是 640×360 原尺寸。左下角显示播放阶段和驱动请求状态。演示使用单独的 `nvidia-demo-profile` 目录，不加载个人 `mpv.conf`，不保存设置，不登录或访问 B 站。

也可以在发布目录的命令提示符运行以下命令。需要随包的 `nvidia-demo.mp4`。第二条仅抓取客户端自己的测试画面，编码会影响性能，测帧率用第三条。

```bat
wiliwili.exe --nvidia-demo -o nvidia-demo.log
wiliwili.exe --nvidia-demo-capture -o capture.log
wiliwili.exe --nvidia-benchmark -o performance.log
```

- 抓帧模式在当前目录写入 `nvidia-frame-0.webp` 至 `nvidia-frame-4.webp`，每个阶段一张，保留驱动指示器。覆盖同名测试文件。
- 连续播放模式沿用专版默认增强设置，不切换模式或窗口大小。日志记录界面帧率、解码方式、解码丢帧数和输出丢帧数。评估插帧请看稳定播放期间 `NVOF` 计数每秒的增量，界面帧率包括重复画面。
- 首次建立驱动资源、切换功能或调整窗口时可能短暂掉帧。光流在快速切镜、遮挡和细小文字附近可能有伪影，可以单独关闭。

## 渲染范围

- Windows x86-64 的 Direct3D 11 硬件渲染器。程序检查实际 D3D11 适配器。其他平台和渲染后端使用原有路径。
- mpv 按实际显示尺寸和视频比例渲染。程序从画布中裁出播放器区域，转成 NV12，向驱动提交 NVIDIA 视频处理扩展请求，再把结果放回原来的位置。单次放大目标最多约 4 倍。等大画面也可请求去压缩伪影。小窗先由 mpv 缩小至显示尺寸，再请求 1:1 处理。驱动会根据负载、内容和系统设置决定是否增强。
- 补帧使用 NVIDIA Optical Flow 5.0 和自定义 D3D11 着色器。每对原帧只估计一次双向运动，按各个时间点分别合成视频画面。客户端弹幕和界面最后叠加。为了得到下一张原帧，画面增加约一个片源帧间隔的延迟，30 fps 对应约 33 毫秒。这里使用视频光流，没有接入依赖游戏场景数据的 DLSS 5。
- 片源帧率乘播放速度后，低于 12 fps、已接近或超过目标时不补帧。绘制速度不足时自动减少补帧。暂停、缓冲、跳转或时序异常时停止合成。超过光流处理尺寸上限时保留超分。光流工作期间临时关闭当前 mpv 实例的 `interpolation`，离开后恢复。
## 从源码构建

运行仓库根目录的 `build-nvidia.cmd`，成功后打开 `build-nvidia\dist`。需要 MSYS2 MINGW64、GCC、CMake、Ninja、pkgconf、zlib 静态库、Git 和 MSYS2 基本工具。可用 `MSYS2_ROOT` 指定安装路径。默认并行编译 4 个任务，可用 `WILI_BUILD_JOBS` 调整。安装含 libx264 的 FFmpeg 并加入 PATH 可自动生成演示片。正常播放不需要外部 FFmpeg。

- 构建会验证 mpv、curl 和 WebP 包的 SHA-256，缓存到 `build-nvidia\downloads`，解压到 `build-nvidia\deps`。首次下载需要访问 GitHub。缺少依赖时会初始化本次编译所需的 Git 子模块。使用 Windows 原生 DLL 加载，避免在本版 mpv 的 D3D11 解码路径上使用内存加载器时出现首帧崩溃。
- `build-nvidia.cmd --test-only` 会检查时序、着色器、五档锐化的像素与颜色、暂停时切换档位、窗口边界、硬件运动估计及三种功能组合。返回 0 表示通过，2 表示部分功能不可用，1 表示构建或画面检查失败。测试只使用合成数据。驱动实际激活仍以屏幕标志或 NVIDIA App 为准。
- 当前客户端仍打开时，可在命令提示符中先执行 `set WILI_DIST_NAME=dist-fps`，再运行构建脚本。新的发布文件会写入 `build-nvidia\dist-fps`。
- 日志和依赖清单在 `build-nvidia\build.log` 和 `build-nvidia\imports.txt`。发布目录的 `SHA256SUMS` 校验 EXE 和 DLL。手工构建时，`-DNVIDIA_VIDEO_AUTO=ON` 选择专版默认值和演示入口，普通构建的增强开关默认关闭。`-DENABLE_NVIDIA_VIDEO=OFF` 可完全不编译增强功能。

接口说明见 [NVIDIA RTX Video](https://developer.nvidia.com/rtx-video-sdk)、[NVIDIA App 的屏幕指示器说明](https://www.nvidia.com/en-us/software/nvidia-app/release-highlights/)、[Optical Flow 编程指南](https://docs.nvidia.com/video-technologies/optical-flow-sdk/nvofa-programming-guide/index.html)和 [Chromium 的 D3D11 请求](https://chromium.googlesource.com/chromium/src/%2B/refs/tags/137.0.7133.0/ui/gl/swap_chain_presenter.cc)。
