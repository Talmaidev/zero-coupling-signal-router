# LINEAR_SPACE_ARCHITECTURE.md — linear space and four render environments

本文定义 linear space 的架构与公式 boundary。它不是“一个线性公式 cover all pipelines”，也不是
把 projection class 和 shadow/palette/lighting 拆成可交叉选择的表；它是：

- **一条共享的外部线性 contract**：输入 decode `D` → 线性域 → 最终显示 encode `Q`。
- **Four closed render environments**: `2D`、`2.5D`、`3D ortho`、
  `3D perspective`。每个环境自带 projection identity 和 shadow/palette/lighting 三套公式；环境之间不交叉
  选择子系统。
- **render environment internals 的实现可替换性**：外部只调用环境暴露的稳定函数槽；公式内部从
  `a+b` 改成 `a*b`，external compositing expression 不变。

## 0. Terminology: what “render environment” means

“环境”在这里不是进程环境，也不是运行时的画质档位。本文的
**render environment (env)** 是一组**closed binding**的渲染公式：

```text
env = projection identity + shadow S + palette P + lighting L + render environment internals 的特效集合
```

**closed binding** 指同一环境内的公式不可拆开与其他环境拼装；
与并发语境的线程死锁无关。

它的约束是：

1. **一次只锁定一个 env**。场景/帧开始时选定，帧内不得切换。
2. **四选一，不拼装**。不存在 `project=2D` 配 `light=3D`、`shadow=2.5D` 配
   `palette=3D` 这种调用；公共 API 不提供按 `S/P/L` 单独选环境的入口。
3. **同一个 env 内的一组公式互相定义**。2.5D 的 height-shear、棱柱 shadow、高度
   tint、带 `N·L` 的 point light，只有放在 `2.5D` 环境里才成立；把它们拆到 2D 或
   3D 环境就失去定义。
4. **特效属于 env 内部**。一个 env 可以注册任意多特效；启动时由该 env 的
   一次 include/工厂调用统一装载，不需要调用方逐项挑选，也不与其他 env 的
   特效混用。
5. **env 之间不共享公式代数**。可以共享纯工具（`D`、`Q`、采样、数学类型），
   不能共享 `S/P/L` 的公共选择权。

## 1. Symbols and domains

| 符号 | 含义 | 域 |
|---|---|---|
| `C_disp` | 显示 encode 的输入颜色 | display domain |
| `C_lin` | 线性光颜色 | linear |
| `D(x)` | display → linear decode | 逐通道 |
| `Q(x)` | linear frame → display 的最终 encode | 逐通道 + HDR shoulder |
| `A_lin` | palette/material albedo | linear |
| `E_self` | 自发光 | linear |
| `L_i` | 第 i 个光的线性贡献 | linear |
| `V_i` | 第 i 个光的可见性 | linear scalar [0,1] |
| `S_i` | 第 i 个光的 occlusion amount | scalar [0,1] |
| `N(p)` | 表面 normal | 世界/视空间单位向量 |
| `p` | 受光点 | 对应环境的 world coordinates |
| `e` | exposure | scalar |

`alpha` 是 coverage，不参与 `D`/`Q` 的颜色 decode。

## 2. Architecture diagram

```mermaid
%%{init: {'theme':'dark', 'themeVariables': {'background':'#0d1117','mainBkg':'#161b22','primaryBorderColor':'#30363d','lineColor':'#8b949e','textColor':'#e6edf3','primaryTextColor':'#e6edf3','clusterBkg':'#0d1117','clusterBorder':'#30363d','edgeLabelBackground':'#161b22'}}}%%
flowchart TB
    SRC["输入：texture / palette 索引 / tint / 光颜色 / occluder"]
    DEC["① 外部 decode D(x)<br/>display → linear"]
    ENV["② 锁定一个 render environment<br/>2D / 2.5D / 3D ortho / 3D perspective<br/>四选一，帧内不可切换"]
    PROJ["env.project<br/>该环境的 projection identity"]
    SH["env.shadow<br/>S_env(p,i) → V_i"]
    PAL["env.palette<br/>P_env(...) → A_lin"]
    LGT["env.light<br/>L_env(...) → L_i"]
    COMP["③ 外部 linear compositing<br/>C = A_lin ⊙ (E_self + Σ L_i V_i + L_amb)"]
    TONE["④ 曝光缩放与 tonemap<br/>C_exp = C·e；tonemap 按各自 contract：3D 前向单输出按最大通道归一，zcsr_light2d 逐通道 Reinhard"]
    ENC["⑤ 外部最终 encode Q(C_tm)<br/>一次 LUT / sRGB"]

    SRC --> DEC --> ENV
    ENV --> PROJ
    ENV --> SH
    ENV --> PAL
    ENV --> LGT
    SH --> COMP
    PAL --> COMP
    LGT --> COMP
    COMP --> TONE --> ENC
```

`①⑤` 是四个环境共用的唯一 decode/encode 点；`③` 是共用的 linear compositing，`④` 的 tonemap 公式随 contract 分别实现（3D 前向按最大通道归一，zcsr_light2d 逐通道 Reinhard），不是同一个共享 Reinhard。
`②` 是一个 environment module，不是三个可独立勾选的子系统。`env.project` 是 render environment identity，
`env.shadow`/`env.palette`/`env.light` 是同一 render environment internals 的三个公式槽。

## 3. External linear contract: decode and encode

### 3.1 Input decode `D`

DISPLAY/SRGB 输入按 sRGB EOTF decode：

\[
D(x)=
\begin{cases}
\dfrac{x}{12.92}, & x \le 0.04045,\\[4pt]
\left(\dfrac{x+0.055}{1.055}\right)^{2.4}, & x > 0.04045.
\end{cases}
\]

- DISPLAY texture 以 `GL_SRGB8_ALPHA8` 存储，由采样器执行同一个 `D`。
- SRGB texture 由 sRGB sampler decode；LINEAR texture passthrough。
- DISPLAY tint、constant albedo 在 CPU submit boundary 调用 `D`；shader 只接收线性值。
- 每个颜色通道只 decode 一次；禁止在 shader 内再按对象选择 γ/线性。

### 3.2 Final encode `Q`

所有 Path A/Path B 先写同一个 RGBA16F 线性帧。`present/read_rgba` 只做一次最终 encode：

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
`Q` 是唯一的显示 encode 点；`DIRECT_SRGB` 是编译期直写档，不参与这条线性帧链。

## 4. Projection identities of the four environments

projection 不是公共下拉框；它属于 render environment identity。以下四段分别属于四个 env，不能互相
注入。

### 4.1 `2D` environment: similarity transform

\[
s_x=\frac{W}{2}+(x-c_x)\,p,\qquad
s_y=\frac{H}{2}+(y-c_y)\,p.
\]

- 不读取 `z`；没有真实 depth。
- 三视图立体感来自分层、occlusion sorting 和美术绘制，不是几何 depth 计算。
- sorting key：host painter order；没有 depth attachment。

### 4.2 `2.5D` environment: height-shear

\[
s_x=\frac{W}{2}+(x-c_x)\,p,\qquad
s_y=\frac{H}{2}+\bigl((y-c_y)-kz\bigr)\,p.
\]

- `k = cot(theta)`，`theta` 是俯视夹角；`k=0` 是 2D 环境的 boundary，不是 2.5D
  环境调用 2D 公式的开关。
- inverse transform：
  \[
  x=c_x+\frac{s_x-W/2}{p},\qquad
  y=c_y+\frac{s_y-H/2}{p}+kz.
  \]
- sorting key：
  \[
  q=k(y-c_y)+z.
  \]
- 该 projection 是仿射拟合：地面保持度量，离地高度线性抬升；没有真实透视 depth。
  它的“立体视觉”是拟合出来的，必须和本环境的 shadow/palette/lighting 一起使用。

### 4.3 `3D ortho` environment: parallel projection

\[
\begin{bmatrix}x_c\\y_c\\z_c\\1\end{bmatrix}
=
M_{ortho}\,M_{view}
\begin{bmatrix}x\\y\\z\\1\end{bmatrix},
\qquad
s_x=\frac{W}{2}(1+x_c),\quad
s_y=\frac{H}{2}(1-y_c).
\]

- `w=1`；parallel light 在 orthographic projection 下没有近大远小。
- depth `d=z_c` 或视空间 depth，由具体 orthographic matrix 定义。
- geometric projection；shadow/lighting 可以按 3D depth 计算。

### 4.4 `3D perspective` environment: central projection

\[
\begin{bmatrix}x_c\\y_c\\z_c\\w_c\end{bmatrix}
=
M_{persp}\,M_{view}
\begin{bmatrix}x\\y\\z\\1\end{bmatrix},
\qquad
s_x=\frac{W}{2}\left(1+\frac{x_c}{w_c}\right),\quad
s_y=\frac{H}{2}\left(1-\frac{y_c}{w_c}\right).
\]

- `w_c` 来自视空间 depth；perspective divide 是真实计算，不是拟合。
- NDC depth `z_ndc = z_c / w_c` 不是视 depth `depth = −z_v`，也不是 depth 缓冲值；perspective shadow、拾取与 depth 映射使用 `z_ndc` 并在 backend profile 中声明裁剪 depth 区间与 viewport depth 范围映射。
- 与 3D ortho 同属真实 depth，但 projection matrix、shadow map、lighting model 属于不同 env，
  不共享选择入口。

## 5. Three formula sets inside an environment

以下 `S/P/L` 是四个 env 的内部实现，不是公共选择项。`S_2D` 不能传给 3D
环境，`L_3P` 也不能塞进 2D 环境；每一组只在所属 env 内成立。

### 5.1 Shadow `S` / visibility `V`

shadow 是逐光的标量可见性，不是颜色，也不进 alpha：

\[
V_i(p)=1-S_i(p),\qquad S_i(p)\in[0,1].
\]

#### `S_2D` (`2D` environment only)

2D occluder 挤出为屏幕空间 mask：

\[
S_{2D}(p)=\max_j M_j(p),
\]

`M_j` 是第 j 个 occluder 在 2D shadow mask 上的 coverage。没有 depth，occlusion 次序由 painter
order 决定；`reverse`、`distance`、`self_shadow` 是 2D shadow mask 的参数，不是 3D
depth 参数。

#### `S_2.5D` (`2.5D` environment only)

2.5D 用“线段 vs 高度棱柱”的可见性：

occluder footprint 为 `[a_x,b_x]×[a_y,b_y]`，高度为 `[0,H]`；
光点为 `o=L_i`，受光点为 `p`，线段方向 `d=p-o`。

\[
t_k^{lo}=\frac{a_k-o_k}{d_k},\qquad
t_k^{hi}=\frac{b_k-o_k}{d_k},
\]

\[
t_{enter}=\max_k \min(t_k^{lo},t_k^{hi}),\qquad
t_{exit}=\min_k \max(t_k^{lo},t_k^{hi}).
\]

若 `[t_enter,t_exit]` 与 `(ε,1-ε)` 有交集，则该 occluder 挡住该光：

\[
S_{2.5D}(p)=\max_j \operatorname{blocked}_j(p,L_i).
\]

`|d_k|<ε` 时退化为“原点是否在 slab 内”的判定，避免除零。
高度 `H` 真实参与：光越低，影子越长。

#### `S_3O` / `S_3P` (`3D ortho` and `3D perspective` only, respectively)

3D 用 shadow map/PCF：

\[
S_{3O}(p)=\operatorname{PCF}\bigl(M_{ortho}(p),d(p)\bigr),
\]

\[
S_{3P}(p)=\operatorname{PCF}\bigl(M_{persp}(p),d(p)\bigr).
\]

可见性实现按环境 ownership，不得混用：`S_2D` 是对地面足迹 AABB 取 max 的二维判定
（`linear_env_2d.c`），`S_2.5D` 是线段-棱柱 slab ray occlusion 判定
（`linear_env_2_5d.c`），`S_3O` 与 `S_3P` 共用同一个 `zcsr_shadow_pcf`
shadow map 核，仅各自传入 orthographic/perspective projection matrix。不得把 2D 的 painter-key depth 当成
3D shadow depth。

### 5.2 Palette `P`

palette 是“进入 lighting 前的颜色选择/映射”，不是 lighting，也不是 shadow。
四类环境的 palette 公式不同：

#### `P_2D` (`2D` environment only)

索引 palette 或渐变带：

\[
A_{2D}=D\bigl(\operatorname{Pal}_{2D}[idx(p)]\bigr)
\quad\text{或}\quad
A_{2D}=D\bigl(\operatorname{Ramp}_{2D}(t(p))\bigr).
\]

`idx`/`t` 来自 2D 美术或 tile；decode 一次后进入线性域。

#### `P_2.5D` (`2.5D` environment only)

palette 带 + 高度/面朝向的 tint：

\[
A_{2.5D}=D\bigl(\operatorname{Ramp}_{2.5D}(t(p),z(p))\bigr)\odot D(\text{tint}).
\]

height-shear 只改变屏幕位置，不改变 palette 的线性 decode；palette 函数可以选择按 `z`
选择不同 ramp 层。

#### `P_3O` (`3D ortho` environment only)

material albedo + tint：

\[
A_{3O}=D\bigl(T_{albedo}(uv)\bigr)\odot D(\text{tint}).
\]

normal、粗糙度、金属度是数据通道，不是颜色；不得做 sRGB decode。

#### `P_3P` (`3D perspective` environment only)

material albedo + tint + 常量线性 grade；距离/大气 grade 为
`OUT_OF_CURRENT_CONTRACT`（不纳入当前 contract，不新增参数/公共 C API/Uniform/
功能承诺，语义待后续定义）：

\[
A_{3P} = (1-g)\,[D(T_{albedo}(uv))\odot D(\text{tint})] + g\,C_{grade},
\qquad g=\mathrm{clamp01}(\text{grade\_amount}).
\]

`Grade` 在线性域执行；`linear_env_3d_perspective` 与 GL 3D frame 仅实现
常量颜色线性混合，没有按距离/大气调制的 `Grade(…, d)` 实现。距离/大气
`Grade(…, d)` 为 `OUT_OF_CURRENT_CONTRACT`（不新增参数/公共 API/Uniform/
承诺）。它属于 perspective environment 的 palette/大气控制，不是最终显示 encode。3D ortho 与 3D
透视可以在内部共享 material decode 工具，但透视多出的 grade 仍是该环境自己的实现项，
不构成公共选择。

### 5.3 Lighting `L`

`C_i` 是光的线性颜色；若外部给的是 display 颜色，先在 submit boundary `D` 一次。
`g_i` 是 gain；`R_i` 是半径；`decay_i` 是 decay 指数。

#### `L_2D` (`2D` environment only)

屏幕/世界平面的径向光，不做 N·L：

\[
L_{2D,i}(p)=C_i\,g_i\,
\frac{\bigl(1-r_i/R_i\bigr)_+^{decay_i}}{r_i+1},
\qquad r_i=\|p-p_i\|_2.
\]

2D 的立体感由 palette 分层和 occlusion sorting 提供，不用 3D normal lighting 伪装。

#### `L_2.5D` (`2.5D` environment only)

含高度的 point light，距离 decay + N·L：

\[
L_{2.5D,i}(p)=C_i\,g_i\,
\frac{\bigl(1-r_i/R_i\bigr)_+^{decay_i}}{r_i+1}
\max\bigl(0,N(p)\cdot\hat d_i\bigr),
\]

\[
d_i=p_i-p,\qquad r_i=\|d_i\|_3,\qquad \hat d_i=d_i/\max(r_i,\epsilon).
\]

`N(p)` 为表面 normal；2.5D 的 normal 支持域由 G-buffer 定义，slope/曲面属于受限范围。

#### `L_3O` (`3D ortho` environment only)

orthographic parallel light：

\[
L_{3O,i}(p)=C_i\,g_i\,
\max\bigl(0,N(p)\cdot(-\hat d_i)\bigr).
\]

没有距离 decay；parallel light 覆盖全屏。shadow 由 `S_3O` 提供。

#### `L_3P` (`3D perspective` environment only)

perspective point light/spot light：

\[
L_{3P,i}(p)=C_i\,g_i\,
\frac{\max\bigl(0,N(p)\cdot\hat d_i\bigr)}{d_i^2}
\operatorname{Spot}_i(d_i,\theta_i).
\]

`1/d_i^2` 是物理平方反比；`Spot` 是 spot light 锥窗。shadow 由 `S_3P` 提供。

## 6. External compositing: formula replacement does not affect callers

external compositing expression 不接收“projection class”参数，也不接收三个子系统的独立选择。它接收一个
已锁定的 env：

\[
C_B=A_{lin}\odot
\left(
E_{self}+\sum_i L_i V_i+L_{amb}
\right),
\]

其中：

\[
A_{lin}=P_{env}(\ldots),\qquad
L_i=L_{env}(\ldots),\qquad
V_i=1-S_{env}(\ldots).
\]

曝光缩放：

\[
C_{exp}=C_B\,e.
\]

Tonemap 按各自 contract 分别实现，不混写：3D 前向单颜色输出只能对最大通道归一；
zcsr_light2d 的逐通道 Reinhard 作用在其独立 G-buffer 目标上。两者不在同一 contract 下。

最终 encode：

\[
C_{out}=Q(C_{tm}).
\]

Path A 的无光/texture pipeline：

\[
C_A=A_{lin}\odot D(\text{tint})\quad\text{(线性域)},\qquad
C_{out}=Q(C_A).
\]

**替换规则**：外部只依赖“函数名 + 输入/输出 contract”，不依赖函数内部的代数。
例如外部式子是

\[
S = ? + ? + \operatorname{func}()
\]

`func` 内部从 `a+b` 改成 `a*b`，只要仍返回同一域、同一量纲的线性值，外部
`S` 的式子、调用点、compositing order 都不变。公式实现可以换，函数名和 contract 不能换。

`Q` 是唯一显示 encode 点；`C_tm` 的 tonemap 在 compositing phase 完成，不写进
`to_display` LUT 之外的另一套 gamma。Path A/B 共享 `D` 与 `Q`，但不共享
shadow、palette、光的求值公式。

## 7. Environment list (no cross-assembly)

| 环境（strongly typed 枚举） | projection identity（space 枚举） | shadow `S` | palette `P` | lighting `L` | carrier / env×backend 状态 |
|---|---|---|---|---|---|
| `ZCSR_LINEAR_ENV_2D` | `ZCSR_SPACE_2D_ORTHO`：similarity transform，无 depth | `S_2D` 2D shadow mask/挤出 | `P_2D` 索引 palette/ramp | `L_2D` 径向光，无 N·L | GL carrier：zcsr_light2d deferred；Coordinator `GL` 格 `IMPLEMENTED`；zcsr_light2d 仅接收最小 `env_input`，不接收整个 render environment object |
| `ZCSR_LINEAR_ENV_2_5D` | `ZCSR_SPACE_2_5D_SHEAR`：height shear 仿射拟合 | `S_2.5D` 高度棱柱 ray/mask | `P_2.5D` ramp + 高度 tint | `L_2.5D` 三维距离 + N·L | GL carrier：zcsr_light2d deferred；Coordinator `GL` 格 `IMPLEMENTED`；同上最小输入 boundary |
| `ZCSR_LINEAR_ENV_3D_ORTHO` | `ZCSR_SPACE_3D_ORTHO`：parallel projection，真实 depth | `S_3O` directional shadow map / PCF | `P_3O` material albedo + tint | `L_3O` parallel light，无距离 decay | GL 3D carrier（`glrender_3d` + `glrender_3d_scene`）消费中性 3D runtime binding；Coordinator `GL` 格 `IMPLEMENTED`；Vulkan/D3D12/Metal 格 `TARGET_UNIMPLEMENTED`（仅架构 slot） |
| `ZCSR_LINEAR_ENV_3D_PERSPECTIVE` | `ZCSR_SPACE_PERSPECTIVE`：central projection，真实 depth | `S_3P` shadow map / PCF；point/spot 在 Tier 0 does not cast shadow | `P_3P` material + tint + 线性 grade | `L_3P` point light/spot light，平方反比 | GL 3D carrier 消费中性 3D runtime binding；Coordinator `GL` 格 `IMPLEMENTED`；Vulkan/D3D12/Metal 格 `TARGET_UNIMPLEMENTED` |

这张表是**四个完整环境**，不是可交叉选择的控制表。不能用第一行的 `S_2D` 配
第四行的 `L_3P`，也不能在帧中间换行；换环境只能换整行。

- `2D`/`2.5D` 的 shadow 和 lighting 必然不同：一个没有真实 depth，一个高度棱柱近似。
- `3D ortho`/`3D perspective` 的 shadow projection matrix 不同；lighting 一个是 parallel light，一个是
  平方反比 point light/spot light。
- `P_3O` 与 `P_3P` 可以在内部共享 material decode 工具，但透视的 `Grade` 是该环境
  自己的实现项；共享工具不等于共享环境入口。
- 所有环境共享 `D`、`Q`、`③` 的 compositing structure；`④` 的 tonemap 公式按各自 contract 分别实现
  （3D 前向按最大通道归一，zcsr_light2d 逐通道 Reinhard），不共享三个子系统的具体代数。

## 8. Carrier and boundaries

- 四个 strongly typed camera：`zcsr_camera_2d` / `zcsr_camera_2_5d` / `zcsr_camera_3d_ortho` /
  `zcsr_camera_3d_persp`，各自独立公开头、module、View 与正反演，不共享内部基类或
  参数块分支。projection generation mechanism（生成脚本 + `projection/*.proj.json` + 入树
  `include/zcsr/generated/*`）见 `docs/PROJECTION_SOURCE_CONTRACT.md`。
- 外部协调层（唯一 public selector）：`include/zcsr/linear_space/coordinator.h`，
  实现于 `modules/linear_space/linear_space.c`（静态库 `zcsr_linear_space`）。一次只
  选择一个封闭环境（projection identity + S + P + L + FX 整体互斥，不拼接）。接通状态按
  env×backend 逐格查询：`zcsr_linear_space_env_backend_status` /
  `_status_name`；GL×四格全部 `IMPLEMENTED`，Vulkan/D3D12/Metal×四格全部
  `TARGET_UNIMPLEMENTED`（仅架构 slot）。`zcsr_linear_space_select`
  仅在该格 `IMPLEMENTED` 时写 `out`；未知 env/backend 或未实现格返回 false 且
  `out` 保持不变。
- 3D 中性运行时 bind：`include/zcsr/linear_space/runtime_binding.h` +
  `modules/linear_space/linear_binding.c`。binding struct `zcsr_linear_space_3d_binding`
  携带 env 身份（`env_id` + Coordinator 选出的 `env`）、camera 派生的
  `view`/`projection`/`camera_position`/viewport，以及中性 `shadow`/`palette` 与
  最多 8 盏显式灯。builder：`zcsr_linear_space_bind_3d_ortho`（orthographic camera + 显式
  near/far）、`zcsr_linear_space_bind_3d_persp`（perspective camera）、
  `zcsr_linear_space_bind_light_ortho`（shadow 光机矩阵）、
  `zcsr_linear_binding_light_default_parallel`。
- 每个 builder 先经 Coordinator `select`，再把 tagged 3D config 交给 env 自身
  `config_valid` 校验；任一步失败都不写 `out`、不触碰调用方 binding。view/proj
  由 strongly typed camera 的 `view_make` 提供 View 参数，binding 层是唯一组装 OpenGL
  列主序 view/projection 矩阵的位置（GL 约定：Y-up NDC、Clip `[-1,1]`、
  DepthRange `[0,1]`、Normal-Z / `GL_LESS` / ClearDepth=1）。
- binding starts 为中性默认：shadow disabled、bias 0、`map_size=0`；palette
  exposure=1、clear_alpha=1、其余 0；`light_count=0`。S/P/L 由调用方在 begin 前
  按所选环境回填，并由 `zcsr_linear_binding_3d_is_valid` / `_light_is_valid`
  （`runtime_binding.h` 内 static inline，carrier 可不链接 env/camera module 即可校验）。
  builder 不搬运 env oracle 的 S/P/L；oracle 不是 carrier 输入。
  环境灯策略：3D_ORTHO 仅允许 parallel，3D_PERSPECTIVE 仅允许 point/spot。
- GL 3D carrier：`modules/glrender/glrender_3d.c` / `glrender_3d_scene.c` 与
  `include/zcsr/gl_render3d.h` / `gl_render3d_scene.h`。`begin`/`begin_shadow`/
  `draw_scene`/`draw_scene_shadow` 直接接收
  `const zcsr_linear_space_3d_binding*`；uniform 取自 binding 的
  view/projection/palette/lights/shadow。GL 不从 eye/target/up 另造第二份
  view/proj，也不独立定义第二份 S/P/L。按 `binding.env_id` 执行策略：
  3D_ORTHO（parallel + albedo*tint + PCF）；3D_PERSPECTIVE（point/spot
  1/r² + spot smoothstep + grade + PCF）。非法 binding 在修改任何 GL 状态前
  fail-closed。GL 是唯一已实现 carrier；Vulkan/D3D12/Metal 仅 slot。
- GPU zcsr_light2d：2D/2.5D 的 forward 与 deferred pipeline；3D 不经过 zcsr_light2d
  G-buffer。3D 走独立的 GL 3D depth 帧（见上条）。zcsr_light2d 自身不选环境、不调
  render environment factory、不持有整个 render environment object；render environment identity 由 Coordinator 选出后经最小输入
  `zcsr_light2d_env_input` 映射进来。
- `LOW/MEDIUM` 是 forward，`HIGH/ULTRA` 是 deferred；四个 quality 档不等于
  四个环境。quality 只选择 lighting algorithm/分辨率/bloom，不改变 render environment identity。
- 统一颜色链：`zcsr_color_pipeline` 管 `D`/`Q`；`present/read_rgba` 只 encode 一次。

### 8.1 GPU binding (2D / 2.5D)

外部协调层先经 Coordinator 选出封闭环境，再把所需最小输入通过
`zcsr_light2d_set_env_input(ctx, in)` 交给 zcsr_light2d，将 render environment identity 写进 GPU lighting
pass。规则：

- zcsr_light2d 内部禁止直接调用 env 工厂或自行选择环境；render environment selection 由外部协调层完成，
  只通过最小输入 `zcsr_light2d_env_input`（`kind, allow_point, allow_parallel,
  allow_spot, require_ray_shadows, require_normals`）传入，不把整个 render environment object
  塞给 zcsr_light2d。`allow_spot` 仅保留为 ABI/JSON 往返字段：SPOT 在 Tier 0 已关闭，
  该标志恒为 false，置 true 会被 `zcsr_light2d_env_input_is_valid` 拒绝。
- render environment identity 到 zcsr_light2d kind 的映射助手 `zcsr_light2d_env_kind_from_linear_env`
  声明在 `include/zcsr/linear_space/light2d_bridge.h`；`light2d.h` 不 include
  任何 linear_space 头。只有 2D→`ENV_2D`、2.5D→`ENV_2_5D` 映射；3D id 返回
  false 且 `out` 不变。
- 仅接受 `ENV_2D` and `ENV_2_5D` binding（且要求 `HIGH`/`ULTRA`，deferred G-buffer）。
  `ENV_3D_ORTHO` / `ENV_3D_PERSPECTIVE` 直接拒绝；zcsr_light2d 的 G-buffer/composite
  是 2D/2.5D carrier，3D 的 depth attachment 和 shadow map 属于独立的 GL 3D carrier，
  不能拿 2.5D 的 height-shear pipeline 冒充。
- after binding 写入 shader 的环境模式：`1` = `ENV_2D`，`2` = `ENV_2_5D`；未知/非法
  kind 在 boundary 拒绝（fail-closed，该光贡献为 0）。不存在旧 zcsr_light2d LEGACY
  公式分支，也不存在 `u_env_kind=0` 的 legacy branch。
- `ENV_2D`：二维距离、无 `N·L`、径向 `pow(1-d/r, decay)/(d+1)`；关闭
  `ray_shadows` 与 `normals`，shadow 回落到 2D shadow mask。允许 point/parallel，
  不允许 spot。
- `ENV_2_5D`：三维距离、`N·L`、同一径向分母；开启 `ray_shadows` 与
  `normals`，ray 测试是线段对高度棱柱。只允许 point。
- `set_options` / `set_quality` / `add_light` 会校验上述约束，binding is not decorative
  标签；unbound 或错配在 lighting 阶段 fail-closed，无内建兜底公式。非法输入保留上一
  有效输入。

GL 3D 线性 pipeline 落在 `include/zcsr/gl_render3d.h` / `gl_render3d_scene.h`：统一
RGBA16F 线性帧带 depth attachment；主 pass 用 binding 的 view/projection，shadow pass
用 binding 的 shadow light_view_projection；有界显式灯列表、线性 exposure 与
palette grade。`gl_render3d_scene.h` 在同一帧上做实例、逐实例 tint、opacity/透明
sorting、最多 3 级距离 LOD 与 AABB 剔除；mesh 可选 metallic-roughness 直接光
PBR-lite，默认 Lambert lighting branch。3D material 的 DISPLAY/SRGB texture 由采样器 decode，LINEAR
texture passthrough；base color/tint/light/ambient/clear/grade/exposure 都按线性输入。

**未纳入当前 contract 的扩展**：glTF/资产导入、骨骼动画、
IBL/environment map、后处理链路；Vulkan/D3D12/Metal carrier 格全部 `TARGET_UNIMPLEMENTED`。

## 9. Domain discipline: borrow discipline, not concrete algebra

**严格模式**是五条域纪律：

1. 每个颜色进入 pipeline 时只 decode 一次，之后只在线性域运算。
2. 每个缓冲有唯一域：G-buffer、lighting buffer、composite frame 是线性；swapchain/readback
   才做显示 encode。
3. shadow/可见性是标量通道，不塞进颜色 alpha，也不参与 `D/Q`。
4. composite 只做一次 tonemap，最终只 encode 一次。
5. 没有隐式跨域转换、没有隐藏魔数、没有把 2D 的艺术近似升级成通用公式。

### 9.1 Adopted writing

- **类型化线性颜色**：颜色在存储层就标记为线性，不让 `float4` 在
  “display/linear”之间靠命名猜。环境 interface 用 `zcsr_linear_rgb`，decode 入口单独命名，
  避免把“packing”误写成“decode”。
- **texture 输入先 decode**：颜色 texture 默认 sRGB sampler；normal/mask 等数据标记为
  linear，不能走颜色 decode。
- **G-buffer 分通道**：albedo、自发光、视空间位置、视空间 normal 分开；lighting
  缓冲单独存在，且是线性 HDR（本仓库用 RGBA16F）。
- **shadow 独立**：shadow 结果只产生 `V_i`/`S_i` 标量，compositing phase 才与 `L_i` 相乘。
- **固定 pass 顺序**：shadow → G-buffer → lighting → composite；composite 只做一次
  `C = A ⊙ (E_self + Σ L_i V_i + L_amb)`、一次 tonemap、一次 `Q`。
- **稳定的公式入口**：`shadow`/`palette`/`light` 函数名和输入输出 contract 不变，
  内部代数可替换；这正好对应“`a+b` 改成 `a*b`，外部调用不变”。

### 9.2 2D art choices that must not be promoted to general formulas

以下条目可以留在 `ENV_2D` 内部，但不能升级成 2.5D/3D 的通用公式。

| 2D 艺术选择 | 问题/boundary | contract 约束 |
|---|---|---|
| composite 里硬 encode `+0.03` 环境项 | 隐藏魔数，改变黑位，不能由美术/环境控制 | 环境项必须为显式 `L_amb` 参数；默认值可取 0.03，不得埋在 shader |
| `hdr = mixed / (mixed + 1)` 无曝光 | Reinhard 会压高光，且没有曝光控制；不是唯一 tonemap | 可选默认；`e` 曝光显式；`Q` 是唯一 encode 点 |
| G-buffer albedo 用 RGBA8 | 线性 albedo 只有 8 位，暗部/高光有量化带；与 16F 光缓冲不匹配 | 严格环境用 RGBA16F 线性 albedo；LDR 只能是显式降级 |
| ShadowBuffer 的 painter key | 2D 前后关系，不是物理 depth；不能投 3D/2.5D shadow | 仅 `ENV_2D` 可保留；`S_2.5D`/`S_3O`/`S_3P` 各自实现 |
| zcsr_light2d shadow mask：中心 + 4 对角采样取 MAX 膨胀（5 样本，非 PCF 平均） | 硬 encode 采样核，换分辨率/projection 会漂；与 3D 前向的 4 对角 tap PCF 是两个不同 algorithm | 只作为 2D 的 default shadow mask；2.5D/3D 各自定义可见性核与 bias |
| point light `1/(distance+1)` + UV 径向 fade | 2D 艺术 decay，不是平方反比；不能当 3D 物理光 | 只进 `L_2D`；`L_2.5D` 用三维距离，`L_3P` 用平方反比 |
| parallel light `normal_z_offset` 调 normal | 用常量压 Z 来伪造 2D normal，3D 会破坏 N·L | 只允许 `ENV_2D` 作为显式艺术参数；3D 用真实 normal |
| `Forward2D` 用 `mat3(MV)` transform normal | 非均匀缩放下 normal 矩阵错误，应使用逆转置 | 3D/2.5D 用逆转置 normal 矩阵；2D 显式记录该限制 |
| 每个 light source 一块 ShadowBuffer，按窗口尺寸、每个摄像机清空重画 | 多摄像机/大目标下分辨率与内容会互相干扰 | shadow 资源按环境/light source/摄像机显式拥有；不复用单缓冲假设 |
| composite 最后乘摄像机 `JE_COLOR` | 这是摄像机调色，不是环境 lighting；会与环境 tint 混淆 | 作为独立 camera grade，放在环境 composite 之外，不参与 `S/P/L` |

### 9.3 Conclusion

采纳**域纪律**和**通道分离**，不采纳 **2D 艺术常数**、**painter-key depth**、
**单 light source 单窗口 shadow 缓冲**、**非均匀缩放 normal transform**。2D 近似不进入 2.5D/3D 公式。


## 10. Module interface definition (contract boundary)

interface 不是按子系统拆成可拼装 shader，也不是运行时可改的 `S/P/L` 选择器，而是四个
render environment factory + 一个 external compositing stage。每个环境头文件只暴露一个工厂；三个公式函数是
render environment internals 的稳定实现，不单独导出给调用方拼装。

```c
/* include/zcsr/linear_space/env_2d.h */
const zcsr_linear_env* zcsr_linear_env_2d(void);

/* include/zcsr/linear_space/env_2_5d.h */
const zcsr_linear_env* zcsr_linear_env_2_5d(void);

/* include/zcsr/linear_space/env_3d_ortho.h */
const zcsr_linear_env* zcsr_linear_env_3d_ortho(void);

/* include/zcsr/linear_space/env_3d_perspective.h */
const zcsr_linear_env* zcsr_linear_env_3d_perspective(void);
```

```c
/* include/zcsr/linear_space/env.h — actual contract */
typedef struct zcsr_linear_env zcsr_linear_env;
struct zcsr_linear_env {
    const char* id;
    bool (*config_valid)(const zcsr_env_config* config);
    void (*project)(const zcsr_linear_env* env,
                    const zcsr_env_config* config,
                    const zcsr_vec3* world,
                    zcsr_screen_point* out_screen);
    float (*shadow)(const zcsr_linear_env* env,
                    const zcsr_shadow_query* query);
    void (*palette)(const zcsr_linear_env* env,
                    const zcsr_palette_query* query,
                    zcsr_linear_rgb* out_linear);
    void (*light)(const zcsr_linear_env* env,
                  const zcsr_light_query* query,
                  const zcsr_vec3* surface,
                  const zcsr_vec3* normal,
                  zcsr_linear_rgb* out_linear);
};
```

使用方式：

```c
#include "zcsr/linear_space/env_2_5d.h"

const zcsr_linear_env* env = zcsr_linear_env_2_5d();
zcsr_env_config cfg;
zcsr_env_config_2_5d(&cfg, width, height, center_x, center_y, px_per_unit,
                     height_shear);

/* 调用方只经由 env 的四个槽；帧内锁定同一个 env。 */
env->project(env, &cfg, &world, &screen);
float v = env->shadow(env, &shadow_query);
env->palette(env, &palette_query, &albedo_linear);
env->light(env, &light_query, &surface, &normal, &light_linear);
```

规则：

- `zcsr_linear_env_2_5d()` 返回的 descriptor bind `2.5D` 的 `project`、`shadow`、
  `palette`、`light`；调用方不能把其中任一槽替换成别的环境。
- 公式实现改名/改代数时，只改 `env_2_5d.c` 内部；工厂名、descriptor 槽名、
  输入/输出 contract 不变。external compositing expression `zcsr_linear_compose` 不需要改。
- 共享的 `D/Q`、线性类型、采样和数学工具放在公共层；它们不携带
  `S/P/L` 的 render environment selection。`zcsr_shadow_pcf` 只被 3D 环境调用，2D/2.5D 不用它。
- 特效注册在 env 内部；一个 env 可以有多个特效，但都在该 env 的工厂返回后
  一起运行。调用方不逐项挑选，也不跨 env 混用。
- 帧内切换 env 是未定义行为；需要换环境时结束当前场景，重新取另一个工厂。
- 游戏开发者可以复制一个 env 源文件做自定义环境，但自定义环境仍必须自带
  projection + `S/P/L` + 特效；不能只替换其中一个槽后继续冒充原 env。

四个 projection identity 对应四套完整环境的 boundary，不是可拼装的控制格。2D 的拟合公式
和 3D 的真算公式不会在同一个公共分支里，也不会出现调用方拿 2D 的 shadow 配
3D 的 light 的 interface。

## 11. Implementation mapping (modules and symbols)

四个环境各自一个 module，公式槽是 `static`，只通过工厂返回的 descriptor 暴露：

| 环境 | 工厂 | projection | shadow | palette | lighting |
|---|---|---|---|---|---|
| `2D` | `zcsr_linear_env_2d()` | similarity transform，忽略 z | AABB mask + height decay | ramp / tint | 径向 decay，无 `N·L` |
| `2.5D` | `zcsr_linear_env_2_5d()` | height-shear，sorting key `k(y-c_y)+z` | 线段 vs 高度棱柱 slab | ramp + 高度 tint | 三维距离 + `N·L` |
| `3D ortho` | `zcsr_linear_env_3d_ortho()` | `view*projection`，`w=1` | 3D PCF | albedo*tint | parallel light |
| `3D perspective` | `zcsr_linear_env_3d_perspective()` | perspective divide `w` | 3D PCF | albedo*tint + 常量线性 grade（距离/大气 grade 为 `OUT_OF_CURRENT_CONTRACT`） | point light/spot light 平方反比 |

公共层只保留：`zcsr_linear_compose`（external compositing）、`zcsr_shadow_pcf`（仅 3D 用）、
`zcsr_mat4_*`（列主序 transform）、`zcsr_env_config_*`（tagged config 构造）。

2D 和 2.5D env 层各自调用对应 camera 的生成正演：`linear_env_2d` module 调
`zcsr_generated_camera_2d_forward`，`linear_env_2_5d` module 调
`zcsr_generated_camera_2_5d_forward`；2.5D painter sorting key 调 `zcsr_camera_2_5d_sort_key`
这一 camera 唯一实现，env 不持有手写 sort_key 副本。两侧还共用一个
**公共代数工具 module** `linear_env_2d_common`（env 侧采样 / 校验工具，不是 camera
projection 实现）。它不是 environment，不参与 render environment selection，也不持有 projection formula（2D 与
2.5D 是四个独立 camera type 中的两个，各有自己的完整计算过程与 View；camera projection
公式分别归 `zcsr_camera_2d` / `zcsr_camera_2_5d`）。公共 module 只留：

- `zcsr_linear_ramp_sample`：两边同一条 ramp 插值。
- `zcsr_linear_palette_height_tint`：同一条 `base*(1+(tint-1)*mix)`；2D 传 `mix=1`，
  2.5D 传 `clamp01(height_tint*z)`。
- `zcsr_linear_radial_fade`：同一条 `pow(1-r/R,decay)/(r+1)`；2D 用二维距离，
  2.5D 用三维距离。
- `zcsr_linear_2d_view_valid` 与 `zcsr_linear_clamp01`：共享校验/钳制。

2D 的 AABB mask shadow 和 2.5D 的线段-棱柱 slab 不相交，所以 shadow 不合并；
2D 无 `N·L`、2.5D 有 `N·L`，所以 lighting 只共享 decay，不共享 normal 项。

CTest 符号名：

- `linear_env`：四个工厂、四套 projection、错 config 拒绝、2D mask、2.5D slab、
  3D 明暗 shadow map、palette/高度 tint/常量线性 grade、四套 lighting 与共享 composite、
  2.5D env sorting key 与 `zcsr_camera_2_5d_sort_key`；公共采样/
  decay/钳制工具。
- `zcsr_linear_space_test`：Coordinator env×backend 状态与 2D/2.5D 最小输入
  boundary。
- `zcsr_linear_space_production`：Coordinator select → zcsr_light2d 几何 +
  lighting（2D 与 2.5D）→ 3D binding → `zcsr_gl_3d_begin` / `draw_scene` / `end`
  的 production pipeline；无可用 GL 上下文时退出码 77（SKIP），不伪造上下文。
- scene_submit 的 3D 生产入口为 `zcsr_scene_submit_3d_begin_ortho` /
  `zcsr_scene_submit_3d_begin_persp`：先经 `zcsr_linear_space_bind_3d_ortho` /
  `bind_3d_persp` 组装 3D binding（中性 S/P/L，调用方在 begin 前回填），再调用
  `zcsr_gl_3d_begin`；bind 或 begin 失败不写成功状态。2.5D sorting key 由
  `zcsr_camera_2_5d_sort_key` 提供（`camera_2_5d` 唯一 CPU ownership）。
- 固定 CTest 名：`zcsr_light2d_test_a`、`zcsr_light2d_test_b`、
  `zcsr_glrender_3d_scale_test`、`camera3d_test`（`zcsr_camera_3d_persp`）、
  `zcsr_glrender_3d_shadow_test`、`gl_depth_stages`、`light2d_scene_lighting`。
