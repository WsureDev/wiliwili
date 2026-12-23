# Android 移植源码存档

本分支保存 2026-12-23 的本机源码，基于 wiliwili v1.6.0（`88e5876`）。Gradle 工程位于 `app/platform/android`，当前目标为 `arm64-v8a`。

## 恢复 Borealis 输入修改

在全新检出的仓库根目录执行一次以下命令。补丁针对子模块提交 `5f08b286`，用于关闭 SDL 鼠标事件合成触摸事件的行为，并保留调试版输入日志。

```sh
git submodule update --init --recursive
git -C library/borealis apply --check ../../scripts/android/borealis-input.patch
git -C library/borealis apply ../../scripts/android/borealis-input.patch
```

## 本机依赖与签名

- 原生依赖的构建脚本在 `scripts/android/Makefile`，使用 macOS NDK 工具链。CMake 从 `scripts/android/jniLibs/arm64-v8a` 读取头文件和库。打包前需将该目录下 `lib/*.so` 复制到 `app/platform/android/app/src/main/jniLibs/arm64-v8a/`。
- 构建前需准备宿主机工具 `library/borealis/libromfs-generator`，可在仓库根目录执行 `bash "$PWD/library/borealis/build_libromfs_generator.sh"`。
- 源码存档不含预编译依赖、APK 或签名密钥。Gradle 仅在存在 `app/platform/android/app/borealis.jks` 且设置了 `WILIWILI_STORE_PASSWORD` 和 `WILIWILI_KEY_PASSWORD` 时启用本地 release 签名。其余情况下可对未签名 APK 单独签名。
