# PROJECTION_SOURCE_CONTRACT.md — 2D/2.5D 投影公式归属与生成源

本文定义 2D 与 2.5D 投影公式在当前树中的归属、生成源、CPU/GL 载体消费方式
与一致性规则。2D 与 2.5D 是两个独立强类型相机：`zcsr_camera_2d`
（`include/zcsr/camera_2d.h`）与 `zcsr_camera_2_5d`（`include/zcsr/camera_2_5d.h`）。
3D 正交、3D 透视公式归各自相机模块，不在本文范围内。

相机参数所有权、投影空间分类和像素策略在 `CAMERA_ARCHITECTURE.md`、
`SPACE_CONTRACT.md` 与 `RENDER2D_CONTRACT.md`。

## 1. 公式

屏幕空间 y-down，原点在视口左上；世界中心映射到视口中心。2D 为平面 `x/y`（无高度项）；2.5D 世界点 `(x, y, z)` 中 `y` 是地面纵深、`z` 是高度。

2D（相似变换，`k = 0`；是 2.5D 公式的代数特例，但不是同一个类型或同一份实现）：

```
s_x = W/2 + (x − c_x) · p
s_y = H/2 + (y − c_y) · p
```

2.5D 高度剪切（`k != 0`）：

```
s_x = W/2 + (x − c_x) · p
s_y = H/2 + ((y − c_y) − k · z) · p
```

- `(c_x, c_y)` = `zcsr_camera_2d` / `zcsr_camera_2_5d` 的 `center_x / center_y`
- `p` = 相机的 `px_per_unit`
- `k` = `zcsr_camera_2_5d.height_shear`；`k = cot(theta)`。数学定义域 `theta ∈ (0°, 90°]`；setter 对区间外有限俯仰直接拒绝（状态不变），不存在便利钳制量程
- `W, H` = 当前 viewport 的像素尺寸（渲染目标为权威尺寸）

2D 分支不使用 `z`；2.5D 分支的 `k · z` 是唯一高度项。两个类型各自持有完整参数块、
自己的 View、forward 映射与逆映射，不共享结构体、不共享 View、不共享公式实现。

逆映射：

```
地面（z = 0）：
x = c_x + (s_x − W/2) / p
y = c_y + (s_y − H/2) / p

已知高度 z（2.5D）：
x = c_x + (s_x − W/2) / p
y = c_y + (s_y − H/2) / p + k · z
```

像素坐标本身不能同时恢复 `x/y/z`；逆映射必须先固定高度。

## 2. 生成源与入树产物

### 2.1 独立生成源（架构要求，不是重复轮子）

2D 与 2.5D 各自是独立相机身份：独立类型、独立生成源、独立产物。每个身份独立持有
完整参数块、自己的 View、forward 与 inverse；生成器只渲染各源中声明的代数行，
不合成第二份公式，也不把两个身份合并进一个共享参数块或一个 `u_k` 分支。这种独立
拆分是架构要求，不是重复实现。

- 生成器：`tools/gen_camera_projection.py`（仅依赖 Python 标准库），由根
  `CMakeLists.txt` 的构建步骤在源或生成器变更时重新渲染。
- 两个独立投影源（`projection/`）：
  - `projection/camera_2d.proj.json` — 2D 相似变换；
  - `projection/camera_2_5d.proj.json` — 2.5D 高度剪切。

### 2.2 四个入树产物

生成器按相机各渲染两个检查入树的产物（`include/zcsr/generated/`）：

| 相机 | CPU forward 内联头 | GLSL Vertex 投影片段头 |
|---|---|---|
| 2D | `camera_2d_forward.h`（内联 `zcsr_generated_camera_2d_forward`） | `camera_2d_projection.h`（宏 `ZCSR_GLSL_CAMERA_2D_PROJECTION`；无剪切项、不声明 `u_k`） |
| 2.5D | `camera_2_5d_forward.h`（内联 `zcsr_generated_camera_2_5d_forward`） | `camera_2_5d_projection.h`（宏 `ZCSR_GLSL_CAMERA_2_5D_PROJECTION`；仅 `z` 项携带 `u_k`） |

- CPU 产物只包含该身份的 forward 投影；逆映射保持手写在相机模块，不由生成器产出。
- GLSL 产物是该身份各套 geo VS 变体（平色 / 纹理 / 法线贴图）复用的 Vertex 投影块；
  每个相机身份拥有自己独立的片段，不得把两个相机身份合并进一个 shader。
- 产物由 CTest `generated_projection_sync` 重生成并与入树产物逐字节比较（见 §5）。

### 2.3 构建与打包

- 根 `CMakeLists.txt`：Python 解释器查找 + `add_custom_command` 生成步骤，依赖两个 `.proj.json` 源与生成器脚本；入树产物由 CTest 做字节比较。
- `android/CMakeLists.txt` 直接使用入树的 `include/zcsr/generated/*`，打包路径不跑 codegen。

## 3. CPU 归属与消费方

公式的 CPU 实现位于强类型相机模块；forward 算术来自上述生成产物，逆映射手写在
相机模块：

| 相机 | 头文件 | CPU 入口 | 自有 View |
|---|---|---|---|
| 2D 相似 | `include/zcsr/camera_2d.h`（`modules/camera_2d/`） | `zcsr_camera_2d_world_to_px`、`zcsr_camera_2d_px_to_world`、`zcsr_camera_2d_world_to_px_size` | `zcsr_camera_2d_view`（`zcsr_camera_2d_view_make`） |
| 2.5D 高度剪切 | `include/zcsr/camera_2_5d.h`（`modules/camera_2_5d/`） | `zcsr_camera_2_5d_world_to_px`、`zcsr_camera_2_5d_px_to_world_at_z`、`zcsr_camera_2_5d_px_to_world_ground`、`zcsr_camera_2_5d_world_to_px_size` | `zcsr_camera_2_5d_view`（`zcsr_camera_2_5d_view_make`） |

消费方：

- `modules/camera_2d/camera_2d.c`：正演调用生成内联
  `zcsr_generated_camera_2d_forward`，无手写第二份 forward 算术。
- `modules/camera_2_5d/camera_2_5d.c`：正演调用
  `zcsr_generated_camera_2_5d_forward`，无手写第二份 forward 算术。
- `modules/glrender/glrender_l2d_geo.c`：6 套 program（2D / 2.5D × 平色 / 纹理 /
  法线贴图），静态注册表 `g_geo[GEO_CAM_COUNT][GEO_VAR_COUNT]`；各套 VS 嵌入
  对应相机的生成 GLSL 宏。2D 3 套不声明 `u_k`，2.5D 3 套声明 `u_k`；
  `zcsr_gl_l2d_geo_begin_2d` 只绑 2D 程序，`zcsr_gl_l2d_geo_begin_2_5d` 只绑
  2.5D 程序。
- `modules/linear_env_2d/linear_env_2d.c`：oracle 正演调用
  `zcsr_generated_camera_2d_forward`。
- `modules/linear_env_2_5d/linear_env_2_5d.c`：oracle 正演调用
  `zcsr_generated_camera_2_5d_forward`；painter 排序键调用 `zcsr_camera_2_5d_sort_key`
  这一相机唯一实现，env 不再持有手写 sort_key 副本（线性环境测试交叉断言 env 排序键与相机 q-key 一致）。
- `modules/linear_env_2d_common/linear_env_2d_common.c`：只提供 ramp / tint / radial 采样与
  视图校验 / 钳制，不持有投影正演。

相机纯浮点计算、零堆、不依赖 GL 与平台；校验失败时 bool 入口返回 `false` 且不写
输出指针。

## 4. GL 载体消费

公开入口：

```c
bool zcsr_gl_l2d_geo_begin_2d(zcsr_gl_renderer* renderer,
                              const zcsr_camera_2d* camera);
bool zcsr_gl_l2d_geo_begin_2_5d(zcsr_gl_renderer* renderer,
                                const zcsr_camera_2_5d* camera);
```

载体边界：

- 不选择环境、不调用工厂；环境归属由 Coordinator（`zcsr_linear_space_select`）
  在提交侧解析。
- `ppu / k` 取自相机实参，viewport 尺寸取自当前 GL viewport；不从旧参数块重建公式。
- 除生成产物外，其他 C 文件或 shader 不得再手写 `W/2 + (x−cx)·p`、`k·z` 或逆映射
  同类算术；逆映射只在 CPU 相机模块实现，GPU 侧没有第二份。
- Light2D CPU 阴影 / 遮罩路径（`modules/light2d/light2d.c`）：地面 footprint、遮挡边与光源位置的屏幕落位统一走内部 `zcsr_l2d_ground_project`——2D 调 `zcsr_camera_2d_world_to_px`，2.5D 调 `zcsr_camera_2_5d_world_to_px(..., wz=0)`；无匹配相机或点 / 结果非有限时 fail-closed、不写 out。投影算术只由对应相机正演持有，不允许并列第二份。`zcsr_l2d_camera_ppu` 仅用于世界单位 → px 的阴影长度换算，属屏幕空间 helper，不重建投影公式。2D/2.5D 相机正演只由本契约的生成产物持有；地面投影一致性容差 1e-4（2D/2.5D 与解析式）。视口始终取 Light2D ctx 自身的 `width/height`：helper 在调用相机正演前把绑定相机复制为局部并覆盖 `view_w/view_h`（2D/2.5D 同），符合 `include/zcsr/light2d.h` 视口契约，相机自身视口字段不会覆盖渲染目标；ctx 尺寸无效时 fail-closed。相机视口与 ctx 视口不一致时按 ctx 半宽半高居中；该情形下 GL 帧路径仍成功、无 latch。

## 5. 测试与一致性

- 强类型相机单元测试：CTest `zcsr_camera_2d_test`、`zcsr_camera_2_5d_test`、
  `zcsr_camera_3d_ortho_test`、`zcsr_camera_3d_persp_test`，校验 forward /
  inverse / `k`-shift 规律 / view-rect 与失败条件。`camera3d_test`（源 `tests/audit/test_camera3d.c`）对应 `zcsr_camera_3d_persp`。
- 生成产物同步守卫：CTest `generated_projection_sync`（`tests/check_generated_projection.cmake`）
  把生成器渲染到临时目录，与入树的四个产物逐字节（MD5）比较；并校验 2D 产物不含
  剪切项 / `u_k`，2.5D 产物携带剪切项 / `u_k`，不允许合并 `u_k` 分支。
- 真实 GL 3.3 Core 读回测试：CTest `zcsr_gl_l2d_geo_readback`
  （`tests/audit/test_gl_l2d_geo_readback.c`）。经生产 API
  `zcsr_gl_l2d_geo_begin_2d` / `begin_2_5d` 配合 `geo_face` / `tex_face` /
  `nmap_face` 渲染到 G-buffer，`glReadPixels` 读回 bbox，与 CPU
  `zcsr_camera_2d_world_to_px` / `zcsr_camera_2_5d_world_to_px` 期望值对比，容差
  ±2px，空帧硬 FAIL；覆盖 2D 与 2.5D 路径及 `tex_face` / `nmap_face` 变体
  （三套 VS × 两相机路径），含近 90° 俯仰边界与 `k=0` 退化情形。无 GL 上下文时 `SKIP_RETURN_CODE 77`；有上下文时读回
  强制，空帧 FAIL。`RESOURCE_LOCK zcsr_gui_display`。
- CPU 与 GL 的屏幕位置一致性由上述真实 GL 读回测试保证；像素级容差只覆盖投影位置，
  不覆盖着色或帧哈希。
- 生产链审计：CTest `zcsr_linear_space_production` 经 Coordinator → Light2D 几何/光照，
  以及 3D 绑定 → GL 3D `draw_scene` 端到端串接。
- 断言范围以上述测试目标的源码为准。

## 6. 当前投影生成源

树内投影正演只来自对应相机身份的独立生成源与入树产物：生成器
`tools/gen_camera_projection.py`、`projection/camera_2d.proj.json`、
`projection/camera_2_5d.proj.json` 与 `include/zcsr/generated/*` 四个产物；
CPU forward 与 GLSL 片段不存在手写第二份投影算术，也不存在共用基类、共用参数块
或 `u_k` 合并分支；树内不保留兼容路径。

## 7. 参考

- 四个投影身份与相机类型：2D 见 `include/zcsr/camera_2d.h`，2.5D 见
  `include/zcsr/camera_2_5d.h`，3D 正交见 `include/zcsr/camera_3d_ortho.h`，3D 透视见
  `include/zcsr/camera_3d_persp.h`；总表见 `docs/CAMERA_ARCHITECTURE.md`
- 投影空间分类：`docs/SPACE_CONTRACT.md`
- 颜色与渲染域：`docs/RENDER2D_CONTRACT.md` §1.1
