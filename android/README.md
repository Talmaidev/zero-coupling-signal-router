# zcsr Android arm64 移植规范

## 范围

本移植范围是引擎 + 原生 demo 在 Android 上的适配：覆盖引擎渲染、输入、音频、资源与原生 demo。它不是桌面 Editor，也不声明完整 Runtime Player/UIM 集成。

## 目标平台契约

| 项 | 值 |
|---|---|
| NDK | r27c |
| ABI | `arm64-v8a`（唯一受支持 ABI） |
| API 基线 | Android 13+（API 33+，`ANDROID_PLATFORM=android-33`） |
| 语言标准 | C17 |
| GL 特性声明 | `uses-gl-es: 0x00030000`（GLES 3.0）；运行上下文为 ES 3.x，ES 3.2 上下文满足 GLES 3.0 下限 |

## 架构

- **入口**：`android.app.NativeActivity`，经 NDK `native_app_glue` 接入；无 Gradle wrapper、无 AAB 流水线。
- **图形**：EGL 1.5 创建 GLESv3 上下文；renderer state 位于 caller buffer；公开 `zcsr/gl_render.h` API 与桌面端一致。
- **输入**：经 `zcsr_input_ext` / `zcsr_input` 处理触摸与键盘。
- **音频**：AAudio mixer 经 `zcsr_mix`，demo 使用生成的 WAV。
- **资源**：APK assets 经 `zcsr_assets_set_android_asset_manager` 绑定。
- **生命周期命令**：`APP_CMD_INIT_WINDOW`、`APP_CMD_TERM_WINDOW`、`APP_CMD_GAINED_FOCUS`、`APP_CMD_LOST_FOCUS`、`APP_CMD_CONFIG_CHANGED`。
- **HOME / resume 恢复**：HOME 触发 EGL renderer 销毁与 surface 分离；重新拉起时重建 EGL/GLES 上下文并重跑场景检查。

## Demo 场景覆盖

- 生成 RGBA 纹理上传、sprite batch、图集 UV 区域、实例化 batch、位图文本；场景按周期旋转。
- 触摸与键盘事件；AAudio mixer 播放生成 WAV。
- Android demo 不依赖 PNG/image/stb_image 解码路径。

## 构建与打包

```bash
# 从仓库根目录运行；构建树必须位于仓库之外，固定布局为 <build-root>/<repo>/<preset>。
SDK=<android-sdk-root>
NDK=<ndk-root>            # NDK r27c
BUILD_ROOT="${ZCSR_BUILD_ROOT:-<build-root>}"
PRESET_DIR="$BUILD_ROOT/<repo>/android-arm64"

cmake -S android -B "$PRESET_DIR" -G "Unix Makefiles" \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-33 \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "$PRESET_DIR" --parallel

ANDROID_SDK_ROOT="$SDK" \
  ZCSR_ANDROID_SO="$PRESET_DIR/libzcsr_phase0.so" \
  ZCSR_ANDROID_APK="$PRESET_DIR/zcsr_phase0_1.0.0_arm64.apk" \
  ZCSR_ANDROID_BUILD_DIR="$BUILD_ROOT/<repo>/android-stage" \
  ZCSR_DEBUG_KEYSTORE=<debug-keystore> ZCSR_DEBUG_STOREPASS=<store-pass> \
  bash tools/android_pack.sh
```

- 签名密钥库必须位于仓库之外；不得提交 `.keystore` 或 `build/` 输出。
- 打包路径：aapt2 link、`.so` 打包、zipalign、apksigner。
- 包 `com.zcsr.phase0`，versionCode 1 / versionName 1.0.0，启动 activity
  `android.app.NativeActivity`，native 库名 `zcsr_phase0`。

## 设备测试断言集合

`tools/test_all_android.sh` 安装 APK、拉起应用、注入触摸与滑动、HOME 后重新拉起，并收集过滤后的设备日志；以下行为判据按该日志核对。脚本顺序执行；触摸注入由 Android InputManager 串行化。

### 上下文与图形判据

- `android boot ok`：原生入口启动成功。
- `1C.0 texture=`：纹理上传完成，filter 为 NEAREST。
- `1C.0 sprite batch PASS`：sprite batch 提交成功。
- `1C.1 atlas PASS`：图集各 UV 区域采样正确。
- `1C.2 instanced PASS`：实例化 batch 提交成功。
- `1C.3 text PASS`：位图文本渲染完成。
- `GLES version:`：冷启动与 HOME resume 后均报告 GLES 上下文版本。

### 输入与音频判据

- `1E input extension initialized`：输入扩展初始化。
- `1E keyboard state initialized`：键盘状态初始化。
- `1E touch:`：触摸事件（点击 + 滑动及拖动事件）到达原生层。
- `1D audio: WAV registered`：WAV 注册；`audio_finished` 报告播放通道。

### 失败判据

任一条件成立即判失败：

- Java `FATAL EXCEPTION` / `AndroidRuntime` 致命异常；
- resume 后进程已退出；
- 过滤日志出现 `GL error` / `GL_INVALID` / `EGL_BAD` 模式；
- 出现 ANR；
- EGL/GLES 上下文在应存在的阶段缺失。

### 设备测试命令

```bash
SDK=<android-sdk-root>
BUILD_ROOT="${ZCSR_BUILD_ROOT:-<build-root>}"

ANDROID_SDK_ROOT="$SDK" \
  ZCSR_ANDROID_APK="$BUILD_ROOT/<repo>/android-arm64/zcsr_phase0_1.0.0_arm64.apk" \
  ZCSR_ANDROID_LOG_DIR="$BUILD_ROOT/<repo>/android-device-logs" \
  bash tools/test_all_android.sh
```

## 约束

- 公开 `zcsr/gl_render.h` API 不随 Android 移植改动。
- Renderer state 位于 caller buffers。
- 无 PNG/image/stb_image 解码依赖进入 Android demo。
- NativeActivity + `android_pack.sh` 是当前打包路径；无 AAB 流水线。
