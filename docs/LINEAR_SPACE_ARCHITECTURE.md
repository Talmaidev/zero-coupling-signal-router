# LINEAR_SPACE_ARCHITECTURE.md — 线性空间、四类投影与三子系统

本文定义线性空间的架构与公式边界。它不是“一个线性公式管所有路径”，而是：

- **一条共享的色彩传输链**：输入解码 → 线性域运算 → 最终显示编码。
- **四类投影上下文**：2D、2.5D、3D 正交、3D 透视。
- **三套独立子系统**：阴影 `S`、色板 `P`、光照 `L`。

四类 × 三套 = 12 个控制格。每个格有自己的几何输入、可见性定义和参数；
共享的只有线性工作域、解码/编码函数和最终合成结构。

## 1. 符号与域

| 符号 | 含义 | 域 |
|---|---|---|
| `C_disp` | 显示编码的输入颜色 | display |
| `C_lin` | 线性光颜色 | linear |
| `D(x)` | display → linear 解码 | 逐通道 |
| `Q(x)` | linear frame → display 的最终编码 | 逐通道 + HDR shoulder |
| `A_lin` | 色板/材质 albedo | linear |
| `E_self` | 自发光 | linear |
| `L_i` | 第 i 个光的线性贡献 | linear |
| `V_i` | 第 i 个光的可见性 | linear scalar [0,1] |
| `S_i` | 第 i 个光的遮挡量 | scalar [0,1] |
| `N(p)` | 表面法线 | 世界/视空间单位向量 |
| `p` | 受光点 | 对应投影类的世界坐标 |
| `e` | exposure | scalar |

`alpha` 是 coverage，不参与 `D`/`Q` 的颜色解码。

## 2. 架构图

```mermaid
flowchart TB
    SRC["输入：纹理 / 色板索引 / tint / 光颜色 / 遮挡体"]
    DEC["① 解码 D(x)<br/>display → linear"]
    PROJ["② 投影上下文 P<br/>2D / 2.5D / 3D ortho / 3D perspective"]
    SH["③ 阴影 S_P(p,i)<br/>V_i = 1 - S_i"]
    PAL["④ 色板 P_P(...)<br/>A_lin"]
    LGT["⑤ 光照 L_P(...)<br/>L_i"]
    COMP["⑥ 线性合成<br/>C = A_lin ⊙ (E_self + Σ L_i V_i + L_amb)"]
    TONE["⑦ 曝光与 tonemap<br/>C_tm = C·e / (1 + C·e)"]
    ENC["⑧ 最终编码 Q(C_tm)<br/>一次 LUT / sRGB"]

    SRC --> DEC --> PROJ
    PROJ --> SH
    PROJ --> PAL
    PROJ --> LGT
    SH --> COMP
    PAL --> COMP
    LGT --> COMP
    COMP --> TONE --> ENC
```

图中 `③④⑤` 是三个独立求值分支；它们只在 `⑥` 的线性合成处汇合。
`①` 和 `⑧` 是所有投影类、所有质量档共用的唯一解码/编码点。

## 3. 统一传输：解码与编码

### 3.1 输入解码 `D`

DISPLAY/SRGB 输入按 sRGB EOTF 解码：

\[
D(x)=
\begin{cases}
\dfrac{x}{12.92}, & x \le 0.04045,\\[4pt]
\left(\dfrac{x+0.055}{1.055}\right)^{2.4}, & x > 0.04045.
\end{cases}
\]

- DISPLAY 纹理以 `GL_SRGB8_ALPHA8` 存储，由采样器执行同一个 `D`。
- SRGB 纹理由 sRGB sampler 解码；LINEAR 纹理直通。
- DISPLAY tint、flat albedo 在 CPU 提交边界调用 `D`；shader 只接收线性值。
- 每个颜色通道只解码一次；禁止在 shader 内再按对象选择 γ/线性。

### 3.2 最终编码 `Q`

所有 Path A/Path B 先写同一个 RGBA16F 线性帧。`present/read_rgba` 只做一次最终编码：

\[
\begin{aligned}
x' &= \max(x, 0),\\
m &= \max(x'_r, x'_g, x'_b),\\
x'' &=
\begin{cases}
x', & m \le 1,\\
\dfrac{x'}{1+(m-1)}, & m > 1,
\end{cases}\\
C_{out} &= \operatorname{clamp}\bigl(\operatorname{LUT}(x''), 0, 1\bigr).
\end{aligned}
\]

`LUT` 由 `zcsr_color_pipeline` 的 `to_display` 生成；默认是 sRGB OETF。
`Q` 是唯一的显示编码点；`DIRECT_SRGB` 是编译期直写档，不参与这条线性帧链。

## 4. 四类投影公式

### 4.1 `2D`：相似变换

\[
s_x=\frac{W}{2}+(x-c_x)\,p,\qquad
s_y=\frac{H}{2}+(y-c_y)\,p.
\]

- 不读取 `z`；没有真实深度。
- 三视图立体感来自分层、遮挡排序和美术绘制，不是几何深度计算。
- 排序键：宿主 painter order；没有深度附件。

### 4.2 `2.5D`：高度剪切

\[
s_x=\frac{W}{2}+(x-c_x)\,p,\qquad
s_y=\frac{H}{2}+\bigl((y-c_y)-kz\bigr)\,p.
\]

- `k = cot(theta)`，`theta` 是俯视夹角；`k=0` 是 2D 边界，不是 2.5D 的退化调用。
- 逆变换：
  \[
  x=c_x+\frac{s_x-W/2}{p},\qquad
  y=c_y+\frac{s_y-H/2}{p}+kz.
  \]
- 排序键：
  \[
  q=k(y-c_y)+z.
  \]
- 该投影是仿射拟合：地面保持度量，离地高度线性抬升；没有真实透视深度。

### 4.3 `3D ortho`：平行投影

\[
\begin{bmatrix}x_c\\y_c\\z_c\\1\end{bmatrix}
=
M_{ortho}\,M_{view}
\begin{bmatrix}x\\y\\z\\1\end{bmatrix},
\qquad
s_x=\frac{W}{2}(1+x_c),\quad
s_y=\frac{H}{2}(1-y_c).
\]

- `w=1`；平行光在正交投影下没有近大远小。
- 深度 `d=z_c` 或视空间深度，由具体正交矩阵定义。
- 真实几何投影；阴影/光照可以按 3D 深度计算。

### 4.4 `3D perspective`：中心投影

\[
\begin{bmatrix}x_c\\y_c\\z_c\\w_c\end{bmatrix}
=
M_{persp}\,M_{view}
\begin{bmatrix}x\\y\\z\\1\end{bmatrix},
\qquad
s_x=\frac{W}{2}\left(1+\frac{x_c}{w_c}\right),\quad
s_y=\frac{H}{2}\left(1-\frac{y_c}{w_c}\right).
\]

- `w_c` 来自视空间深度；透视除法是真实计算，不是拟合。
- 深度 `d=z_c/w_c`，可用于透视阴影、点光/聚光衰减。
- 与 3D 正交共享“真实深度”，但投影矩阵和阴影贴图不同。

## 5. 三套子系统

### 5.1 阴影 `S` / 可见性 `V`

阴影是逐光的标量可见性，不是颜色，也不进 alpha：

\[
V_i(p)=1-S_i(p),\qquad S_i(p)\in[0,1].
\]

#### `S_2D`

2D 遮挡体挤出为屏幕空间掩码：

\[
S_{2D}(p)=\max_j M_j(p),
\]

`M_j` 是第 j 个遮挡体在 2D 掩码上的 coverage。没有深度，遮挡次序由 painter order
决定；`reverse`、`distance`、`self_shadow` 是 2D 掩码的参数，不是 3D 深度参数。

#### `S_2.5D`

2.5D 用“线段 vs 高度棱柱”的可见性：

遮挡体 footprint 为 `[a_x,b_x]×[a_y,b_y]`，高度为 `[0,H]`；
光点为 `o=L_i`，受光点为 `p`，线段方向 `d=p-o`。

\[
t_k^{lo}=\frac{a_k-o_k}{d_k},\qquad
t_k^{hi}=\frac{b_k-o_k}{d_k},
\]

\[
t_{enter}=\max_k \min(t_k^{lo},t_k^{hi}),\qquad
t_{exit}=\min_k \max(t_k^{lo},t_k^{hi}).
\]

若 `[t_enter,t_exit]` 与 `(ε,1-ε)` 有交集，则该遮挡体挡住该光：

\[
S_{2.5D}(p)=\max_j \operatorname{blocked}_j(p,L_i).
\]

`|d_k|<ε` 时退化为“原点是否在 slab 内”的判定，避免除零。
高度 `H` 真实参与：光越低，影子越长。

#### `S_3O` 与 `S_3P`

3D 用阴影贴图/PCF：

\[
S_{3O}(p)=\operatorname{PCF}\bigl(M_{ortho}(p),d(p)\bigr),
\]

\[
S_{3P}(p)=\operatorname{PCF}\bigl(M_{persp}(p),d(p)\bigr).
\]

两者的可见性公式同形，但投影矩阵、深度范围和软阴影核不同；不得把 2D 的
painter-key 深度当成 3D 阴影深度。

### 5.2 色板 `P`

色板是“进入光照前的颜色选择/映射”，不是光照，也不是阴影。
四类投影的色板公式族不同：

#### `P_2D`

索引色板或渐变带：

\[
A_{2D}=D\bigl(\operatorname{Pal}_{2D}[idx(p)]\bigr)
\quad\text{或}\quad
A_{2D}=D\bigl(\operatorname{Ramp}_{2D}(t(p))\bigr).
\]

`idx`/`t` 来自 2D 美术或 tile；解码一次后进入线性域。

#### `P_2.5D`

色板带 + 高度/面朝向的 tint：

\[
A_{2.5D}=D\bigl(\operatorname{Ramp}_{2.5D}(t(p),z(p))\bigr)\odot D(\text{tint}).
\]

高度剪切只改变屏幕位置，不改变色板的线性解码；色板函数可以选择按 `z`
选择不同 ramp 层。

#### `P_3O`

材质 albedo + tint：

\[
A_{3O}=D\bigl(T_{albedo}(uv)\bigr)\odot D(\text{tint}).
\]

法线、粗糙度、金属度是数据通道，不是颜色；不得做 sRGB 解码。

#### `P_3P`

材质 albedo + tint + 距离/大气 grade：

\[
A_{3P}=\operatorname{Grade}_{3P}\bigl(
D(T_{albedo}(uv))\odot D(\text{tint}),\,d
\bigr).
\]

`Grade` 在线性域执行；它属于透视场景的色板/大气控制，不是最终显示编码。
3D 正交与 3D 透视可以共享材质解码，但透视多出的距离 grade 是独立控制项。

### 5.3 光照 `L`

`C_i` 是光的线性颜色；若外部给的是 display 颜色，先在提交边界 `D` 一次。
`g_i` 是 gain；`R_i` 是半径；`decay_i` 是衰减指数。

#### `L_2D`

屏幕/世界平面的径向光，不做 N·L：

\[
L_{2D,i}(p)=C_i\,g_i\,
\frac{\bigl(1-r_i/R_i\bigr)_+^{decay_i}}{r_i+1},
\qquad r_i=\|p-p_i\|_2.
\]

2D 的立体感由色板分层和遮挡排序提供，不用 3D 法线光照伪装。

#### `L_2.5D`

含高度的点光，距离衰减 + N·L：

\[
L_{2.5D,i}(p)=C_i\,g_i\,
\frac{\bigl(1-r_i/R_i\bigr)_+^{decay_i}}{r_i+1}
\max\bigl(0,N(p)\cdot\hat d_i\bigr),
\]

\[
d_i=p_i-p,\qquad r_i=\|d_i\|_3,\qquad \hat d_i=d_i/\max(r_i,\epsilon).
\]

`N(p)` 为表面法线；2.5D 的法线支持域由 G-buffer 定义，斜面/曲面属于受限范围。

#### `L_3O`

正交平行光：

\[
L_{3O,i}(p)=C_i\,g_i\,
\max\bigl(0,N(p)\cdot(-\hat d_i)\bigr).
\]

没有距离衰减；平行光覆盖全屏。阴影由 `S_3O` 提供。

#### `L_3P`

透视点光/聚光：

\[
L_{3P,i}(p)=C_i\,g_i\,
\frac{\max\bigl(0,N(p)\cdot\hat d_i\bigr)}{d_i^2}
\operatorname{Spot}_i(d_i,\theta_i).
\]

`1/d_i^2` 是物理平方反比；`Spot` 是聚光锥窗。阴影由 `S_3P` 提供。

## 6. 合成与编码

Path B 的线性合成式（阴影、色板、光在此汇合）：

\[
C_B=A_{lin}\odot
\left(
E_{self}+\sum_i L_i V_i+L_{amb}
\right).
\]

曝光与 tonemap：

\[
C_{exp}=C_B\,e,\qquad
C_{tm}=\frac{C_{exp}}{1+C_{exp}}.
\]

最终编码：

\[
C_{out}=Q(C_{tm}).
\]

Path A 的无光/贴图路径：

\[
C_A=A_{lin}\odot D(\text{tint})\quad\text{(线性域)},\qquad
C_{out}=Q(C_A).
\]

注意：`Q` 是唯一显示编码点；`C_tm` 的 tonemap 在合成阶段完成，不写进
`to_display` LUT 之外的另一套 gamma。Path A/B 共享 `D` 与 `Q`，但不共享
阴影、色板、光的求值公式。

## 7. 4×3 控制矩阵

| 投影类 | 阴影 `S` | 色板 `P` | 光照 `L` |
|---|---|---|---|
| `2D` | `S_2D`：2D 掩码/挤出 | `P_2D`：索引色板/ramp | `L_2D`：径向光，无 N·L |
| `2.5D` | `S_2.5D`：高度棱柱 ray/mask | `P_2.5D`：ramp + 高度 tint | `L_2.5D`：三维距离 + N·L |
| `3D ortho` | `S_3O`：ortho shadow map | `P_3O`：材质 albedo + tint | `L_3O`：平行光，无距离衰减 |
| `3D perspective` | `S_3P`：perspective/spot shadow | `P_3P`：材质 albedo + tint + 距离 grade | `L_3P`：点光/聚光，平方反比 |

这不是 12 条重复公式：

- `2D`/`2.5D` 的阴影和光照必然不同：一个没有真实深度，一个高度棱柱近似。
- `3D ortho`/`3D perspective` 的阴影投影矩阵不同；光照一个是平行光，一个是
  平方反比点光/聚光。
- `P_3O` 与 `P_3P` 可以共享材质解码，但透视的 `Grade` 是独立项；共享是显式
  允许的，不是把两格混成一个公式。
- 所有格共享 `D`、`Q` 和 `⑥` 的合成结构，不共享三个子系统的具体代数。

## 8. 当前载体与边界

- `zcsr_camera`：2D/2.5D 投影；2D 走 `height_shear=0` 显式分支，2.5D 走
  height_shear。公式由 `projection/height_shear.proj` 单源生成。
- `zcsr_scene_camera`：3D 正交 CPU 投影；`zcsr_camera3d`：3D 透视 CPU 投影。
- GPU Light2D：已实现 2D/2.5D 的 forward 与 deferred 路径；3D 正交/透视
  尚无深度正确的光栅化，只有 CPU 投影/projected quad。
- `LOW/MEDIUM` 是 forward，`HIGH/ULTRA` 是 deferred；四个 quality 档不等于
  四类投影。quality 只选择光照算法/分辨率/bloom，不改变 4×3 投影定义。
- 统一颜色链：`zcsr_color_pipeline` 管 `D`/`Q`；`present/read_rgba` 只编码一次。

## 9. Joy 线性空间做法的参考

Joy 的参考价值不是“照抄 4×3 矩阵”，而是它的线性域纪律：

1. `Renderer::Color` 在进入着色器前转换到线性空间，作为 `JE_COLOR`。
2. G-buffer 存漫反射、自发光、视空间位置、视空间法线；光照缓冲也是 16F 线性。
3. `CameraDefer2DPass.shader` 的合成是
   `glowing = self + light + 0.03`、
   `mixed = albedo * glowing`、
   `hdr = mixed / (mixed + 1)`，
   注释明确“G-buffer 和光缓冲是线性，swapchain 的 sRGB 格式做最终编码”。
4. 阴影在独立 ShadowBuffer 中以逐光强度/深度 key 合成，不塞进颜色公式。
5. 它的 Light2D 只有一条 2D 延迟管线；没有 3D 正交/透视的四类公式。其
   painter-key 阴影不能直接搬进 3D。

可借用：输入先线性化、G-buffer 分通道、阴影/光/色板分离、合成只做一次
tonemap、最终只编码一次。不可借用：把 Joy 的单条 2D 光照公式当成四类投影的
统一公式。

## 10. 与代码的接口边界

后续四组代码只需围绕以下四个纯函数族实现，不需要把 12 个格写成 12 个巨型
shader：

```text
project(P, world) -> screen, depth, sort_key
shadow(P, light, world) -> V        # [0,1]
palette(P, material, uv, t) -> A_lin
light(P, light, world, normal) -> L_lin
```

`P` 是投影类；`shadow`/`palette`/`light` 是三个独立子系统。组合器只负责：

```text
C = palette(P) ⊙ (self + Σ light(P) * shadow(P) + ambient)
```

这样四组代码的边界由公式定义，不会在实现时把 2D 的拟合公式和 3D 的真算公式
混在同一个分支里。
