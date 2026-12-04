# Redmi K70 Ultra（rothko / MT6989）ACK 6.18.66

本分支提供 rothko 的 ACK 6.18.66 单内核适配源码。从 [Android Common Kernel](https://android.googlesource.com/kernel/common/+/841e14e620234600bd125d0a860a7a8039446620) 的 android17-6.18-lts 提交 `841e14e620234600bd125d0a860a7a8039446620` 整理而来。原始交付源码为 `550d5b5c5a4aab5b4a2d21a4da10fce7e28151c0`，原始内核 ELF Build ID 为 `007b31193532a9eedc656efd0b626be5c87dfdab`。

GitHub 发布提交的父提交为 `9464c196cbe75ba5304b15d5851bb104706d4381`。上段记录的是实际使用的 ACK 6.18.66 源码基线。

## 构建

在配套的 Android ACK / Kleaf 工作区，把本分支检出为 `common/`。工作区还需要匹配的 `build/kernel`、`external`、`prebuilts` 和 `tools/bazel`。原构建使用 Bazel 8.7.0 和 Kleaf `cdaf8a663270411b6864193b32c30f0166756677`。

按原配置准备 `common/firmware/rothko/` 下的本地设备输入。文件名由 `arch/arm64/configs/rothko_165_rekernel_defconfig` 中的 `CONFIG_EXTRA_FIRMWARE` 指定，需从自己的匹配设备输入或既有构建资料取得。工作区根目录执行：

```bash
tools/bazel run --config=fast --jobs=8 --lto=none \
  --repository_disable_download \
  --incompatible_autoload_build_config_constants=if_unset \
  --override_module=gbl="$PWD/build/kernel/kleaf/bzlmod/dev_fake_modules/gbl" \
  --defconfig_fragment=//common:rothko_nogz_vhe_n12_165_rekernel_defconfigs \
  //common:rothko_dist -- --destdir="$PWD/out/rothko/dist-6.18.66"
```

原始 6.18.66 构建成功并有实机启动记录。公开树移除了 8 个 Android.mk、未引用的 Mali 头和本地设备固件输入，保留原始 ACK 贡献说明于 [README-ACK.md](README-ACK.md)。公开分支尚未在干净环境完整复建。单内核交付、LKM 模块化实验与 7.3 分属不同构建，使用各自匹配的源码和产物。
