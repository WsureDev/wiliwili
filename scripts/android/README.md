# Android ARM64 构建

工程位于 `app/platform/android`。先在仓库根目录执行 `git submodule update --init --recursive`。Android 编译复用仓库根目录源码，不需要在 JNI 目录中创建符号链接。

## 准备依赖

1. 安装 JDK 17、Android SDK 34、Build Tools 34.0.0、CMake 3.22.1 和 NDK。默认 NDK 版本是 27.3.13750724，可用 `-PwiliNdkVersion` 和 `-PwiliCmakeVersion` 指定本机版本。
2. 在宿主机上构建 `libromfs-generator`。macOS/Linux 可执行 `bash "$PWD/library/borealis/build_libromfs_generator.sh"`。Windows 可复用桌面 CMake 构建目录里的 `library/borealis/library/lib/extern/libromfs/generator/libromfs-generator.exe`。
3. 原生依赖默认位于 `scripts/android/jniLibs/arm64-v8a`。如有匹配版本的依赖目录，用 `-PwiliDeps` 传绝对路径。macOS 上沿用原移植的 [Makefile](Makefile)，设置 `ANDROID_NDK` 后在 `scripts/android` 目录执行 `make`。该脚本使用 Darwin 工具链、Meson 和 Ninja。它和应用的 Gradle 构建分开执行。

依赖目录下的 `include` 需要提供 mpv、FFmpeg JNI、SDL2 和 curl 头文件。`lib` 应提供以下动态库，Gradle 会自动从该目录取库，不用再复制到 `src/main/jniLibs`。

```text
libmpv.so       libavcodec.so   libavdevice.so  libavfilter.so  libavformat.so
libavutil.so    libswresample.so  libswscale.so  libSDL2.so     libcurl.so
```

SDL2 与打包的 Java 部分使用 2.32.10。FFmpeg 需要启用 JNI 和 MediaCodec，mpv 需要提供 `mediacodec_embed`。可将静态 `libwebp.a`、`libsharpyuv.a` 和对应头文件放到同一前缀，以启用 WebP。

## 构建应用

在 `app/platform/android` 中执行 `./gradlew assembleDebug`。Windows 在已设置 `ANDROID_HOME`、`JAVA_HOME` 的 PowerShell 中可执行以下命令。这里的 `$deps` 和 `$generator` 分别指向依赖目录和宿主机可执行文件。

```powershell
.\gradlew.bat assembleDebug "-PwiliNdkVersion=27.0.12077973" "-PwiliDeps=$deps" "-PwiliRomfsGenerator=$generator"
```

若离线缓存仅缺 AAPT2，可追加 `"-Pandroid.aapt2FromMavenOverride=$env:ANDROID_HOME\build-tools\34.0.0\aapt2.exe"`。输出为 `app/build/outputs/apk/debug/wiliwili-arm64-v8a.apk`。仓库不包含预编译库、APK、签名私钥或密码。仅在存在 `app/borealis.jks` 且设置了 `WILIWILI_STORE_PASSWORD` 和 `WILIWILI_KEY_PASSWORD` 时启用本地 release 签名。

## 输入调试

普通包通过 AndroidManifest 设置 `SDL_MOUSE_TOUCH_EVENTS=0`，避免一次鼠标点击合成第二次触摸。`-PINPUT_DEBUG` 使用独立构建目录和带 `.inputdebug` 后缀的包名。需要更细的原生输入日志时，以下可选补丁适用于 Borealis 子模块 `5f08b286`。在仓库根目录执行，完成调试后用 `git -C library/borealis apply -R --ignore-space-change ../../scripts/android/borealis-input.patch` 撤销该补丁。

```sh
git -C library/borealis apply --check --ignore-space-change ../../scripts/android/borealis-input.patch
git -C library/borealis apply --ignore-space-change ../../scripts/android/borealis-input.patch
```
