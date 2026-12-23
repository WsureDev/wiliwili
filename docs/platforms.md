# base 的平台分层

`base` 是两个归档的合并分支。两个归档保留原始实现，后续共用代码在 `base` 开发。

## 功能与编译目标

| 目标 | 选择方式 | 视频实现 |
| --- | --- | --- |
| Windows x64 专版 | [build-nvidia.cmd](../build-nvidia.cmd) | D3D11、RTX VSR、五档锐化、NVIDIA 光流补帧 60 / 120 / 144 FPS、本地演示 |
| Windows x64 普通 D3D11 | `ENABLE_NVIDIA_VIDEO=ON`，`NVIDIA_VIDEO_AUTO=OFF` | 同一处理器，增强默认关闭，无演示入口 |
| Windows 通用桌面 | `ENABLE_NVIDIA_VIDEO=OFF` | 原有 libmpv 渲染，无 NVIDIA 实现或驱动依赖 |
| Android arm64-v8a | [Gradle 工程](../scripts/android/README.md) | SDL、GLES、MediaCodec、原生 Surface 和复制回退 |
| 其他目标 | 原平台工具链 | 保持原有渲染路径，沿用共享业务逻辑 |

[CMake 后端选择](../cmake/VideoBackends.cmake)只向应用目标添加所需的实现文件和编译定义。平台源码放在 `wiliwili/platform`，共享源码扫描不会把它们编入其他平台。Windows 驱动能力在运行时检查。实际输出还取决于视频帧率、显示器刷新率、GPU 能力及驱动设置。VSR 请求状态不代表驱动已实际增强画面。

## 共享逻辑

- [过滤规则](../wiliwili/include/domain/content_filter.hpp)只处理标记、作者和分区 ID，不依赖 UI、设备或网络。API 解析层负责识别推广和规范化分区 ID。首页和直播列表在组装首屏或追加页时应用同一套规则。
- [屏蔽设置](../wiliwili/source/fragment/settings_filter.cpp)读写原有配置键。沿用 Android 归档的初始值，首次开启首页广告过滤，默认屏蔽直播大区 ID 16。已保存的选择优先，包括空列表。屏蔽整个大区也覆盖未来新增的子分区。取消其中一个子分区时保留其余已知子分区的屏蔽状态。重新勾选全部子分区后合并为大区。目录请求失败时仍可使用缓存。
- [直播线路选择](../wiliwili/include/presenter/live_sources.hpp)按请求画质挑选可用线路并去重。播放器按当前画质切换 CDN 或编码，过期的播放请求不覆盖新选择。
- [播放策略](../wiliwili/include/video/playback.hpp)负责尺寸、播放速度、帧率预算及帧调度。`MPVCore` 管理 mpv 生命周期、事件和渲染回调。

## 接口与扩展

- [D3D11Processor](../wiliwili/include/video/d3d11_processor.hpp)接收本次绘制借用的输出纹理与播放信息。处理器可调用原生渲染与重复帧回调。返回失败时由播放器直接绘制原图。重置、丢弃历史和状态查询有独立接口。[NVIDIA 实现](../wiliwili/platform/windows/nvidia/provider.cpp)创建处理器、注册参数并绑定设置控件，驱动调用与着色器均留在同目录。
- [NativeSurface](../wiliwili/include/video/native_surface.hpp)管理系统合成的视频平面。平台工厂在 mpv 初始化前选择解码方式。没有有效 Surface 时走 libmpv 绘制。[Android 实现](../wiliwili/platform/android/android_video.cpp)管理 JNI 引用、Surface 重建、布局、镜像与线程亲和性。应用退到后台时仍由平台负责通知 Surface 生命周期。
- 新增 AMD D3D11 实现时，在独立目录实现处理器、工厂、选项和设置绑定。每个构建只链接一套工厂。需要多厂商共存时由单一工厂根据实际适配器选实现。新增掌机目标时先复用其现有渲染器，只有独立视频平面才需要实现 `NativeSurface`。非 D3D11 设备无须依赖 D3D11 纹理类型。当前没有新增 AMD 或掌机专用增强算法。

## 本地检查

初始化子模块后，用 C++17 编译器从仓库根目录运行以下测试。测试无需账号或网络。

```sh
c++ -std=c++17 -I wiliwili/include -I wiliwili/include/api \
  -I library/borealis/library/include/borealis/extern tests/content_filter.cpp -o build-filter-test
./build-filter-test
c++ -std=c++17 -I wiliwili/include tests/nvidia_video_policy.cpp -o build-policy-test
./build-policy-test
```

Windows 专版的 `build-nvidia.cmd --test-only` 还会执行 D3D11 像素、锐化、窗口边界和光流测试。修改后端选择时，同时构建关闭 NVIDIA 功能的桌面版和 Android 版，检查生成的构建文件只包含对应实现。
