# PROJECTION_SOURCE_CONTRACT.md — 2D/2.5D height-shear 单一公式源

本文定义 `zcsr_camera` 的 2D 与 2.5D 投影公式的唯一来源、生成物和消费点。
相机参数所有权、投影空间分类和像素策略在 `CAMERA_ARCHITECTURE.md`、
`SPACE_CONTRACT.md` 与 `RENDER2D_CONTRACT.md`。

## 1. 公式

屏幕空间 y-down，原点在 viewport 中心。世界点 `(x, y, z)`，地面 `z = 0`。

2D（`k = 0`，显式分支，不是 2.5D 的退化调用）：

```
s_x = W/2 + (x − c_x) · p
s_y = H/2 + (y − c_y) · p
```

2.5D 高度剪切（`k != 0`）：

```
s_x = W/2 + (x − c_x) · p
s_y = H/2 + ((y − c_y) − k · z) · p
```

- `(c_x, c_y)` = `zcsr_camera.center_x/center_y`
- `p` = `zcsr_camera.px_per_unit`
- `k` = `zcsr_camera.height_shear`；`k = cot(theta)`，`theta ∈ [20, 90]`
- `W, H` = 当前 viewport 的像素尺寸

2D 分支不使用 `z`；2.5D 分支的 `k · z` 是唯一高度项。两者共享参数块和
`zcsr_camera` 类型，不共享公式实现。

逆映射：

```
地面（z = 0）：
x = c_x + (s_x − W/2) / p
y = c_y + (s_y − H/2) / p

已知高度 z：
x = c_x + (s_x − W/2) / p
y = c_y + (s_y − H/2) / p + k · z
```

像素坐标本身不能同时恢复 `x/y/z`；逆映射必须先固定高度。

## 2. 单一来源

公式的唯一文本源是 `projection/height_shear.proj`。`tools/gen_projection_height_shear.py`
在 CMake configure 阶段把它生成到
`<build>/generated/zcsr_projection_height_shear.h`，其中同时包含：

- CPU C 内联函数：
  - `zcsr_projection_height_shear_forward_2d`
  - `zcsr_projection_height_shear_forward_height_shear`
  - `zcsr_projection_height_shear_inverse_ground`
  - `zcsr_projection_height_shear_inverse_known_height`
- GLSL 函数字符串 `ZCSR_PROJECTION_HEIGHT_SHEAR_GLSL`，只生成 2.5D forward
  函数 `zcsr_projection_height_shear_forward`。

消费点：

| 消费点 | 使用生成物 | 说明 |
|---|---|---|
| `modules/camera/camera.c` | C forward_2d / forward_height_shear / inverse_ground | `zcsr_camera_world_to_px` 按 `k == 0` 选择显式 2D 分支，否则 2.5D；`zcsr_camera_px_to_world` 用地面逆映射 |
| `modules/glrender/glrender_l2d_geo.c` | GLSL forward 函数 | `geo_vs` 与 `geo_tex_vs` 共用同一函数；`u_cam/u_ppu/u_k/u_view` 只提供参数 |
| `integration/testmain.c` | 公共 `zcsr_camera_world_to_px` | 不再手写第三份 forward |

`camera.h` 的稳定入口 `zcsr_camera_world_to_px` / `zcsr_camera_px_to_world`
不变；生成的是实现，不是新的公共 API。其他 C 文件或 shader 不得再手写
`W/2 + (x−cx)·p`、`k·z` 或 inverse 的同类算术。

## 3. `.proj` 受限语法

`projection/height_shear.proj` 是行式受限文本：

```
projection height_shear
section forward_2d
sx = vw * 0.5 + (wx - cx) * ppu
sy = vh * 0.5 + (wy - cy) * ppu
section forward_height_shear
...
```

约束：

- 只允许 `section <name>` 和 `name = expression` 两类行；`#` 开头为注释。
- 表达式只含标识符、十进制数、`+ - * /` 和圆括号。
- 不允许循环、分支、函数调用、纹理采样、矩阵、字符串、宏或第二个投影项。
- 生成器只做语法解析和名字映射，不做常量折叠或表达式求值；表达式文本
  原样进入 C/GLSL，数字在 C 侧补 `f` 后缀。
- 每个 section 的输入/输出名固定；缺失 section、重复赋值、未知 section 在
  生成阶段报错，configure 失败。
- `height_shear.proj` 只描述这一个投影族；3D 正交、3D 透视和 2D 虚拟正交
  是独立模块/独立公式，不混入本文件。

## 4. 构建门

- 生成在 CMake configure 阶段执行；`projection/height_shear.proj` 被列入
  `CMAKE_CONFIGURE_DEPENDS`，源文件改动会触发重新生成。
- 生成头文件只进入 `zcsr_camera` 与 `zcsr_glrender` 的私有 include 路径。
- 生成失败或 Python 不可用：configure 直接失败，不回退到手写公式。
- 没有第二个手写副本作为 fallback；`testmain` 也走公共相机入口。

## 5. 测试与一致性

`tests/test_light2d_math.c` 验证 2D/2.5D round-trip、`k`-shift 规律和
view-rect；`integration/testmain.c` 的 `project()` 直接调用
`zcsr_camera_world_to_px`，不构造独立公式。CPU 与 GPU 的屏幕位置一致性由
同一生成表达式保证；像素级容差只覆盖投影位置，不覆盖着色或帧哈希。

## 6. 参考

- 相机参数和四类投影：`include/zcsr/camera.h`、`docs/CAMERA_ARCHITECTURE.md`
- 投影空间分类：`docs/SPACE_CONTRACT.md`
- 颜色与渲染域：`docs/RENDER2D_CONTRACT.md` §1.1
- 生成器：`tools/gen_projection_height_shear.py`
- 公式源：`projection/height_shear.proj`
