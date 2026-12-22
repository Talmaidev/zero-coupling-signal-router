# GL Backend Contract

This document is normative for `modules/glrender` and its platform leaves. It
opens with a non-normative architecture map in section 0 and then
covers exactly five things: entry-point management, ABI, platform address
resolution, the persistent-mapped instance ring, and the instanced state cache.
It extends Ruling 9 of `DECISIONS.md`; it does not replace any rule there.

Nothing in this document raises the minimum GL version. The rendering floor
stays OpenGL 3.3 core / GLES 3.0, with macOS at 4.1 core. Written deployment
baselines and the per-platform deployment matrix are fixed in section 10:
Android 13+ (API 33+), Windows 10+, Linux 2026 / SteamOS current PC baseline,
and macOS 15+.

## 0. Architecture map

This section is a reading map for the rest of the document. It draws what the
contract requires of `modules/glrender` and its platform leaves, and how the
module pieces sit against those requirements; where a figure and the normative
text differ, the text in sections 1 to 13 wins. Every figure names the contract
sections it illustrates by number only.

`must` and `required` state an absolute requirement, `must not` and `never` state an
absolute prohibition, and `may` names a genuine option. Where a rule is an engine
policy rather than a GL requirement, the text says so explicitly.

### 0.1 How to read the labels

- Solid-border boxes and arrows describe the module structure: the public
  header, the `zcsr_glrender` module split, the platform leaves, and the lifecycle
  order in `glrender.c`.
- Dashed-border boxes and arrows mark contract-required mechanisms described
  normatively in sections 1 to 13: the per-slot fence ring
  `inst_slot_fence`, the `render_failed` latch, `ring_validate_cursor` /
  `ring_validate_slot`, `inst_wraps`, `inst_diag_drew`, the six-domain cache
  split, the creation-phase drains and the public read-only predicate
  `zcsr_gl_renderer_failed`. The normative text in sections 1 to 13 is
  authoritative wherever a figure label differs.

```mermaid
%%{init: {'theme':'dark', 'themeVariables': {'background':'#0d1117','mainBkg':'#161b22','primaryBorderColor':'#30363d','lineColor':'#8b949e','textColor':'#e6edf3','primaryTextColor':'#e6edf3','clusterBkg':'#0d1117','clusterBorder':'#30363d','edgeLabelBackground':'#161b22'}}}%%
flowchart LR
  classDef target fill:#fbfbfb,stroke:#555,stroke-width:1px,stroke-dasharray:5 5,color:#111111
  classDef current fill:#ffffff,stroke:#222,stroke-width:1px,color:#111111
  EX["solid border: module structure"]
  TG["dashed border: contract-required mechanism"]
  class EX current
  class TG target
```

### 0.2 Layering and ownership

The stack is five bands: consumers of the public header, the public header
itself, the `zcsr_glrender` core, one platform leaf per target, and the GL driver.
Each band is thinner than the one above it and owns exactly one kind of thing.

```mermaid
%%{init: {'theme':'dark', 'themeVariables': {'background':'#0d1117','mainBkg':'#161b22','primaryBorderColor':'#30363d','lineColor':'#8b949e','textColor':'#e6edf3','primaryTextColor':'#e6edf3','clusterBkg':'#0d1117','clusterBorder':'#30363d','edgeLabelBackground':'#161b22'}}}%%
flowchart TB
  subgraph UPPER["Upper layer: consumers of zcsr/gl_render.h"]
    U_L2D["modules/light2d"]
    U_SPR["modules/sprite"]
    U_SUB["modules/scene_submit and scene_render"]
    U_UI["modules/ui GL backend v2"]
    U_3D["3D scene pipeline via gl_render3d.h"]
  end

  subgraph API["Public boundary: include/zcsr/gl_render.h"]
    A_OPQ["zcsr_gl_renderer: opaque struct<br/>caller-owned buffer, no runtime heap"]
    A_RT["one renderer per process<br/>not thread-safe"]
    A_SZ["ZCSR_GL_RENDERER_BYTES is a reservation ceiling<br/>zcsr_gl_renderer_bytes_required is the actual size"]
  end

  subgraph CORE["modules/glrender: backend core"]
    C_TIER["Entry tiers section 3<br/>frozen floor, module-required, engine optional"]
    C_CAP["Capability classification section 2<br/>address and capability asked separately"]
    C_SUB["Draw paths<br/>sprite, 3D, instanced FULL POS_UV COMPACT, text, GPU timer"]
    C_RING["Instanced ring section 8<br/>persistent mapped or GL_DYNAMIC_DRAW<br/>fence ring, latch and validators"]
    C_CACHE["Instanced state cache section 9<br/>six validity bits"]
    C_RES["Resource owners<br/>programs, VAOs, VBOs, FBOs, textures"]
  end

  subgraph LEAF["Platform leaves: exactly one compiled per target"]
    L_WGL["glrender_platform_wgl.c"]
    L_GLX["glrender_platform_glx.c"]
    L_EGL["glrender_platform_egl.c"]
    L_EGLW["glrender_platform_egl_wayland.c"]
    L_COCOA["glrender_cocoa.m"]
    L_HEAD["glrender_platform_headless.c"]
  end

  subgraph DRV["GL driver"]
    D_CTX["Context and command stream"]
    D_GPU["GPU memory and sync objects"]
  end

  U_L2D --> A_OPQ
  U_SPR --> A_OPQ
  U_SUB --> A_OPQ
  U_UI --> A_OPQ
  U_3D --> A_OPQ
  A_OPQ --> C_SUB
  A_RT --> C_TIER
  A_SZ --> C_SUB
  C_TIER --> C_CAP
  C_SUB --> C_RING
  C_SUB --> C_CACHE
  C_SUB --> C_RES
  C_RING --> C_RES
  C_CAP --> LEAF
  C_RES --> LEAF
  L_WGL --> D_CTX
  L_GLX --> D_CTX
  L_EGL --> D_CTX
  L_EGLW --> D_CTX
  L_COCOA --> D_CTX
  L_HEAD --> D_CTX
  D_CTX --> D_GPU

  classDef target fill:#fbfbfb,stroke:#555,stroke-width:1px,stroke-dasharray:5 5,color:#111111
  class C_TIER,C_CAP,C_CACHE target
```

The header fixes three facts that the rest of the stack relies on: the renderer
object lives in a caller-owned, properly aligned buffer whose size is reported by
`zcsr_gl_renderer_bytes_required()` (contract section 7.3); there is one renderer
per process and it is not thread-safe, because backend slots are translation-unit
statics (sections 4 and 7.2); and the buffer is never heap-allocated by the
backend. The driver owns the context's command stream and GPU memory; the
platform leaf owns the native handles and the resolver; `zcsr_glrender` owns the GL
objects, while each entry-point slot is owned by the module that consumes it (section 4).

The caller-owned buffer must also satisfy the fundamental/extended alignment
precondition of section 7.3. The public header states that precondition
(`include/zcsr/gl_render.h`); section 7.3 repeats it normatively.

| Resource | Owner | Declaration |
|---|---|---|
| Renderer object `struct zcsr_gl_renderer` | Caller allocates the buffer; `zcsr_glrender` initialises it in place | Header declaration; section 7.3; `zcsr_gl_create` rejects an undersized buffer |
| GL context and native surface handles | The renderer owns its context exclusively and shares it with nobody; the leaf stores the native handles inside the renderer | Section 8.8; `glrender_internal.h` context block; `glrender_platform_*.c` |
| GL buffers, VAOs, programs, FBOs, textures | `zcsr_glrender`, released by the module destroy paths | `glrender.c` destroy order; `zcsr_gl_core_destroy`, `zcsr_gl_instanced_destroy` |
| Persistent mapping `inst_persist_map` | `zcsr_glrender`; created at admission, unmapped and deleted at teardown, buffer deleted on degrade | Sections 8.1 and 8.8 |
| Per-slot fences `inst_slot_fence` | `zcsr_glrender`; deleted on a satisfied wait or at teardown; reclaimed with the context when GL cleanup is skipped | Sections 8.3, 8.4 and 8.8 |
| Entry-point slots | The module that consumes them; translation-unit statics, re-resolved per renderer creation | Sections 3, 4 and 7.2 |
| Instance arrays and game assets passed in by the caller | The caller | Header declarations; section 8.7 |

Contract items in this figure: the entry-tier discipline of section 3 (one
loader table, no per-tier classification), the API-family-first capability
classification of section 2.1, the six-domain cache of section 9, and the fence
ring, latch and validators of section 8.

### 0.3 Renderer creation and ring admission

Creation is a fixed order: platform init first (ending with GLAD base-entry
loading and actual-context validation, sections 2.1 and 10), then capability
detection, then core init, then the instanced ring, then the zcsr_light2d extension.
The ring's admission gate is a separate decision with exactly three exits:
persistent ring, degraded `GL_DYNAMIC_DRAW` ring, or failed renderer creation.

```mermaid
%%{init: {'theme':'dark', 'themeVariables': {'background':'#0d1117','mainBkg':'#161b22','primaryBorderColor':'#30363d','lineColor':'#8b949e','textColor':'#e6edf3','primaryTextColor':'#e6edf3','clusterBkg':'#0d1117','clusterBorder':'#30363d','edgeLabelBackground':'#161b22'}}}%%
flowchart TB
  START["zcsr_gl_create: surface, buffer, bytes"] --> SZ{"bytes at least zcsr_gl_renderer_bytes_required"}
  SZ -->|no| NULLRET["return NULL"]
  SZ -->|yes| P0["zcsr_gl_platform_init on the platform leaf"]
  P0 --> TMP["Temporary legacy context becomes current"]
  TMP --> BSC["Resolve bootstrap entries only on WGL<br/>wglCreateContextAttribsARB, wglChoosePixelFormatARB<br/>not part of a renderer slot set, section 7.1"]
  BSC --> CTX["Final core context on the native window surface<br/>GL 3.3 core, GLES 3.0, macOS 4.1 core"]
  CTX --> BK["Resolve backend entries after the final context is current<br/>every creation and every slot, section 7.2"]
  BK --> CAP["Classify version and extensions, section 2.1<br/>desktop 3.3 core plus ARB, desktop 4.4 core,<br/>GLES 3.0, GLES 3.1 plus EXT, macOS 4.1 core"]
  CAP --> CORE["zcsr_gl_core_init"]
  CORE --> INST["zcsr_gl_instanced_init"]
  INST --> ADM{"Nine admission conditions, section 8.1"}
  ADM -->|conditions 1 to 9 hold| READY["inst_persist_ready = true<br/>persistent ring, ZCSR_INST_PERSISTENT_SLOTS = 3 slots"]
  ADM -->|condition 1 or 9 fails| DEG["degrade: destroy partial buffer<br/>inst_persist_ready = false<br/>new GL_DYNAMIC_DRAW ring, ZCSR_GL_INSTANCE_SLOTS = 8 slots"]
  ADM -->|condition 2 to 7 unresolved| DEG
  ADM -->|"GL error / OOM / GL_CONTEXT_LOST / drain exhausted / unexplained NULL"| FAIL["fail renderer creation<br/>log recorded codes<br/>after terminal: no GL call<br/>unshared context via platform leaf"]
  READY --> L2D["zcsr_gl_l2d_init"]
  DEG --> L2D
  L2D --> OK["return renderer"]
  FAIL --> NULLRET

  classDef target fill:#fbfbfb,stroke:#555,stroke-width:1px,stroke-dasharray:5 5,color:#111111
  class TMP,BSC,CAP,ADM,READY,DEG target
```

The classification band in figure 2 is not a list of capabilities the code may
branch on freely: section 2 requires the address question and the capability
question to stay separate, and section 2.1 fixes the order in which they are
asked, API family first. The admission gate is section 8.1's nine conditions;
its outcomes come from the failure table of that section — only condition 1 or 9
failing, or conditions 2–7 remaining unresolved, degrades; every other failure
ends renderer creation. "Unsupported" and "failed" never share a code path.

| Exit | Trigger | Result |
|---|---|---|
| Persistent ring | All nine conditions hold | `inst_persist_ready = true`, 3 slots, `glBufferStorage` plus persistent coherent mapping |
| Degrade | Condition 1 or 9 fails, or conditions 2–7 do not resolve | Partial buffer destroyed, fresh `GL_DYNAMIC_DRAW` ring with 8 slots, `inst_persist_ready = false` |
| Fail creation | Any GL error from a creation-stage call (persistent, degraded or plain `GL_DYNAMIC_DRAW`), `GL_OUT_OF_MEMORY`, `GL_CONTEXT_LOST` (0x0507), drain exhausted, unexplained NULL mapping, or a stale terminal code | No renderer; recorded codes are logged; after a terminal condition no further GL call; the unshared platform context is destroyed via the platform leaf |
| Context creation failure | Frozen floor entry missing or platform refusal | No renderer; section 3 |

### 0.4 Persistent ring: memory and cursor layout

The ring is `slots x slot_cap`, one GL buffer object, and for the persistent path
one coherent mapping of the whole object. The cursor is three fields, and each
answers a different question: which slot is active, how much of it this frame has
reserved, and how many same-frame wraps have been spent.

```mermaid
%%{init: {'theme':'dark', 'themeVariables': {'background':'#0d1117','mainBkg':'#161b22','primaryBorderColor':'#30363d','lineColor':'#8b949e','textColor':'#e6edf3','primaryTextColor':'#e6edf3','clusterBkg':'#0d1117','clusterBorder':'#30363d','edgeLabelBackground':'#161b22'}}}%%
flowchart TB
  subgraph RING["r->inst_vbo: one GL buffer object"]
    S0["slot 0<br/>offset 0 to slot_cap"]
    S1["slot 1<br/>offset slot_cap to 2 slot_cap"]
    S2["slot 2<br/>offset 2 slot_cap to 3 slot_cap"]
  end

  subgraph MAP["Persistent path, admitted by section 8.1"]
    P_MAP["r->inst_persist_map<br/>coherent persistent mapping of the whole buffer"]
    P_FLAG["r->inst_persist_ready"]
    P_FENCE["r->inst_slot_fence array<br/>ZCSR_INST_PERSISTENT_SLOTS = 3, one per slot"]
  end

  subgraph DEG["Degraded path, GL_DYNAMIC_DRAW"]
    D_BUF["separate GL_DYNAMIC_DRAW buffer<br/>ZCSR_GL_INSTANCE_SLOTS = 8 slots"]
    D_SUB["updates via glBufferSubData<br/>no map, no per-slot fences"]
  end

  subgraph PLAIN["Plain path, FULL and POS_UV tiers"]
    PL_BUF["independent GL_DYNAMIC_DRAW buffer<br/>indexed by plain_slot, not the ring"]
  end

  subgraph CUR["Cursor, section 8.2"]
    C_SLOT["inst_slot: active slot"]
    C_OFF["inst_frame_off: reserved bytes this frame"]
    C_WRAP["inst_wraps: same-frame wraps spent"]
  end

  subgraph DIAG["Diagnostic read path, section 8.5"]
    DG["bind slot 0 attribute base, read offset 0<br/>writes no cursor field<br/>sets inst_diag_drew"]
  end

  P_MAP --> RING
  P_FLAG --> P_MAP
  P_FENCE --> S0
  P_FENCE --> S1
  P_FENCE --> S2
  CUR --> RING
  DG --> S0

  classDef target fill:#fbfbfb,stroke:#555,stroke-width:1px,stroke-dasharray:5 5,color:#111111
  class P_FENCE,C_WRAP,DG target
```

`slot_cap = ZCSR_GL_MAX_INSTANCES x stride`, and the total allocation is
`slots x slot_cap`; stride is bounded at build time by
`ZCSR_GL_MAX_INSTANCE_STRIDE` (section 8.7). `zcsr_inst_slot_count(r)` is the
single source for the slot count: 3 when `inst_persist_ready`, otherwise 8. The
per-slot fence array is part of renderer state, but it is indexed only on the
persistent path; the degraded `GL_DYNAMIC_DRAW` path never indexes it. Indexing it
above the persistent slot count is rejected by `ring_validate_cursor` /
`ring_validate_slot` (section 8.3). The diagnostic read binds slot 0's
attribute base itself and touches none of `inst_slot`, `inst_frame_off`,
`inst_wraps`; it only records that a slot 0 diagnostic read has not yet been
fenced.

| Field | Group | Meaning | Kind |
|---|---|---|---|
| `render_failed` | Renderer-wide | Latch, section 8.6 | contract |
| `inst_persist_ready` | Renderer-wide | Persistent ring admitted, section 8.1 | state |
| `inst_skip_upload` | Renderer-wide | Diagnostic toggle, section 8.5 | state |
| `inst_diag_drew` | Renderer-wide | Diagnostic reads awaiting a fence, section 8.5 | contract |
| `inst_persist_map` | Renderer-wide | Mapped pointer, non-NULL only when admitted | state |
| `inst_vbo` | Renderer-wide | Ring buffer object | state |
| `inst_slot_fence` | Per slot | Whether the GPU finished commands against slot `s` | contract |
| `inst_slot` | Cursor | Active slot, written only by `ring_wrap` and `advance_frame` | state |
| `inst_frame_off` | Cursor | Bytes reserved this frame, may only grow | state |
| `inst_wraps` | Cursor | Same-frame wraps spent, reset at the frame boundary | contract |
| `plain_vbo` | Plain ring | Independent `GL_DYNAMIC_DRAW` buffer for the `FULL` / `POS_UV` plain tier; not the instanced ring | state |
| `plain_slot` | Plain ring | Active plain ring slot index, `0..ZCSR_GL_INSTANCE_SLOTS-1`; reset/rotated on plain wrap | state |
| `plain_frame_off` | Plain ring | Bytes reserved in the active plain slot this frame; reset on wrap/frame boundary | state |
| `inst_orphan` | Renderer-wide | Orphan-on-upload toggle; effective only on the degraded `GL_DYNAMIC_DRAW` instanced ring, no effect on the persistent ring | state |

Plain-boundary note: `plain_vbo`, `plain_slot` and `plain_frame_off` belong to the
separate plain `GL_DYNAMIC_DRAW` ring, not to the instanced ring. They do not
participate in `ring_validate_cursor` / `ring_validate_slot`, the §8.4 enter-wait, the
§8.7 fence guard or the wrap budget. `inst_orphan` has no effect on the persistent
ring (section 8.7).

### 0.5 Slot states and the renderer-wide latch

A slot is Free, Active, Pending or Waiting. The latch is not a slot state: it
overrides every slot row and has no outgoing transition except destruction by the
owner.

```mermaid
%%{init: {'theme':'dark', 'themeVariables': {'background':'#0d1117','mainBkg':'#161b22','primaryBorderColor':'#30363d','lineColor':'#8b949e','textColor':'#e6edf3','primaryTextColor':'#e6edf3','clusterBkg':'#0d1117','clusterBorder':'#30363d','edgeLabelBackground':'#161b22'}}}%%
stateDiagram-v2
    [*] --> Free : init, fence NULL, not inst_slot
    Free --> Active : frame boundary rotates cursor to this slot
    Active --> Active : append above inst_frame_off, fence NULL
    Active --> Pending : leave current, fence created
    Pending --> Pending : leave called again, previous fence deleted
    Pending --> Active : enter wait returns ALREADY_SIGNALED or CONDITION_SATISFIED, fence deleted
    Pending --> Waiting : enter wait returns GL_TIMEOUT_EXPIRED, fence kept
    Waiting --> Waiting : retry wait returns GL_TIMEOUT_EXPIRED
    Waiting --> Active : retry wait signals, fence deleted
    Pending --> RENDER_FAILED : GL_WAIT_FAILED or unexpected status
    Waiting --> RENDER_FAILED : GL_WAIT_FAILED or unexpected status
    Active --> RENDER_FAILED : enter target differs from inst_slot
    Free --> RENDER_FAILED : ring_validate_cursor rejects cursor state
    Active --> RENDER_FAILED : ring_validate_cursor rejects cursor state
    Pending --> RENDER_FAILED : ring_validate_slot rejects slot argument
    Waiting --> RENDER_FAILED : ring_validate_slot rejects slot argument

    state RENDER_FAILED {
        [*] --> Latched
        Latched : render_failed = true
        Latched : every draw returns nothing submitted
        Latched : every upload is refused
        Latched : no in-place recovery, no glFinish drain
    }

    RENDER_FAILED --> [*] : owner destroys and recreates the renderer

    note right of RENDER_FAILED
        Latch set by glFenceSync NULL in leave,
        GL_WAIT_FAILED, or any contract or cursor check.
        Cleared by nothing inside the renderer.
    end note
```

Free means fence NULL and the slot is not `inst_slot`; Active means fence NULL
and it is the cursor slot. Pending and Waiting both hold a fence, the difference
being whether the last wait timed out. A timeout is not a latch: it keeps the
fence, leaves the batch uncommitted and is retried later (section 8.4). Every
other failure in the table of section 8.6 sets `render_failed`, which is never
cleared in place. `fence == NULL` never means "never used": an Active slot with a
NULL fence may still have GPU work reading it, which is why `inst_frame_off` may
only grow (section 8.2).

### 0.6 Batch submission guard chain

One batch passes a single ordered chain. The chain is written so that a bound
refuses a batch and costs a frame, while a contract check latches the renderer
and costs the renderer (sections 8.6 and 8.7). The ordering is part of the
proof: `count` is bounded before any arithmetic uses it, the offset check guards
against a state bug instead of papering over it with a wrap, and the offset is
committed only after the slot is known writable.

```mermaid
%%{init: {'theme':'dark', 'themeVariables': {'background':'#0d1117','mainBkg':'#161b22','primaryBorderColor':'#30363d','lineColor':'#8b949e','textColor':'#e6edf3','primaryTextColor':'#e6edf3','clusterBkg':'#0d1117','clusterBorder':'#30363d','edgeLabelBackground':'#161b22'}}}%%
flowchart TB
  B["Batch: count, stride, src"] --> V["ring_validate_cursor, section 8.3"]
  V -->|fails or render_failed already set| LATCH["render_failed = true<br/>logged, return false"]
  V --> STR{"contract check: stride in 1 to ZCSR_GL_MAX_INSTANCE_STRIDE"}
  STR -->|fails| LATCH
  STR --> B1{"bound 1: count at most ZCSR_GL_MAX_INSTANCES"}
  B1 -->|exceeds| REFUSE["return false: refused batch<br/>no counter, no frame_off, no wrap budget"]
  B1 --> OFF{"contract check: inst_frame_off at most slot_cap"}
  OFF -->|exceeds| LATCH
  OFF --> Z0{"count equals 0"}
  Z0 -->|yes| NOOP["early success no-op, section 8.7<br/>no upload, no counter"]
  Z0 -->|no| B2{"bound 2: need at most slot_cap minus inst_frame_off"}
  B2 -->|does not fit| WRAP["ring_wrap, section 8.3"]
  WRAP --> B3{"bound 3: inst_wraps below slot_count minus 1"}
  B3 -->|budget spent| REFUSE
  B3 -->|budget left| LV["inst_slot_leave of current slot<br/>fence created"]
  LV -->|fence creation fails| LATCH
  LV --> ROT["rotate inst_slot, inst_frame_off = 0, inst_wraps plus 1"]
  ROT --> B2
  B2 -->|fits| OFS["frame_off = inst_frame_off<br/>offset = inst_slot times slot_cap plus frame_off"]
  OFS --> EN["inst_slot_enter of inst_slot, section 8.4<br/>if slot 0 and inst_diag_drew, leave 0 and clear flag<br/>fence wait"]
  EN -->|slot argument invalid or target differs| LATCH
  EN -->|wait failed or unexpected status| LATCH
  EN -->|GL_TIMEOUT_EXPIRED| TMO["fence kept, slot untouched<br/>return false, offset not committed"]
  EN -->|fence NULL or wait satisfied| CM["commit inst_frame_off = frame_off plus need"]
  CM --> UPD["persistent path: memcpy into mapped range<br/>DynamicDraw path: glBufferSubData"]
  UPD --> CNT["counters after the update in its own branch, section 8.7<br/>map_writes, upload_calls, upload_bytes"]
  CNT --> DRAW["issue draw"]
  B -.->|inst_skip_upload on a persistent ring| DIAG["diagnostic read, section 8.5<br/>draw against slot 0 base, no upload, no counter<br/>cursor untouched, inst_diag_drew set"]

  classDef target fill:#fbfbfb,stroke:#555,stroke-width:1px,stroke-dasharray:5 5,color:#111111
  class V,WRAP,LV,EN,DIAG target
```

The first line of the batch helper is `ring_validate_cursor(r)` and cannot be
delegated to `ring_wrap()`: when the batch fits, `ring_wrap()` is never called,
so an invalid cursor on the DynamicDraw path would otherwise reach the offset
arithmetic unchecked. The three contract checks are stride out of range,
`inst_frame_off > slot_cap`, and an invalid cursor state; the three bounds are
`count`, the remaining space in the active slot, and the wrap budget of
`slot_count - 1` (section 8.7). Counters increment on the path of the operation
they count: `stat_inst_upload_bytes` advances after the mapped `memcpy` on the
persistent path and after the `glBufferSubData` is issued on the DynamicDraw
path, never for a diagnostic draw and never for a refused batch.

### 0.7 Six-domain state cache and invalidation

The cache mirrors only the state the module itself set, in six independent
domains, one validity bit each. Absence of cached knowledge is never treated
as proof that GL state is as desired.

```mermaid
%%{init: {'theme':'dark', 'themeVariables': {'background':'#0d1117','mainBkg':'#161b22','primaryBorderColor':'#30363d','lineColor':'#8b949e','textColor':'#e6edf3','primaryTextColor':'#e6edf3','clusterBkg':'#0d1117','clusterBorder':'#30363d','edgeLabelBackground':'#161b22'}}}%%
flowchart LR
  subgraph INV["Invalidation sources"]
    I_ALL["zcsr_gl_state_cache_invalidate<br/>every internal pass that binds its own<br/>program, VAO, texture unit or viewport"]
    I_VP["External pass changes GL_VIEWPORT rectangle"]
    I_SIZE["Drawable dimensions change"]
    I_UNI["External pass changes a uniform or program"]
    I_RELINK["Program relink succeeds"]
    I_TEX["Cached texture deleted or recreated"]
    I_VAO["Cached VAO deleted or recreated"]
    I_END["zcsr_gl_instanced_end_state<br/>unbinds VAO 0 and records it valid"]
  end

  subgraph BITS["Six domains"]
    V_VP["st_vp_valid<br/>cached w and h only, no x or y"]
    V_PROG["st_program_valid<br/>cached program name"]
    V_UV["st_uview_valid<br/>u_view dimensions"]
    V_VAO["st_vao_valid<br/>cached VAO name"]
    V_T0["st_tex0_valid<br/>unit 0 binding"]
    V_T1["st_tex1_valid<br/>unit 1 binding"]
  end

  subgraph OUT["Not cache domains"]
    N1["Active texture unit"]
    N2["VAO attribute base"]
    N3["Blend, depth, cull, scissor, framebuffer, samplers, attribute pointers"]
  end

  I_ALL --> V_VP
  I_ALL --> V_PROG
  I_ALL --> V_UV
  I_ALL --> V_VAO
  I_ALL --> V_T0
  I_ALL --> V_T1
  I_VP --> V_VP
  I_SIZE --> V_VP
  I_SIZE --> V_UV
  I_UNI --> V_PROG
  I_RELINK --> V_PROG
  I_RELINK --> V_UV
  I_TEX --> V_T0
  I_TEX --> V_T1
  I_VAO --> V_VAO
  I_END --> V_VAO
  V_VP -.->|issued only after glViewport| N2
  V_T0 -.->|unit set explicitly before every check| N1

  classDef target fill:#fbfbfb,stroke:#555,stroke-width:1px,stroke-dasharray:5 5,color:#111111
  class V_VP,V_PROG,V_UV,V_VAO,V_T0,V_T1 target
```

The two halves of the viewport rule must not merge: `st_program_valid` is about
program identity, `st_uview_valid` is about the drawable dimensions that feed
`u_view`, and `st_vp_valid` records a `(0, 0, drawable_width, drawable_height)`
viewport that was actually issued. Because `st_vp_valid` stores only width and
height, any pass that changes the `GL_VIEWPORT` rectangle must clear it even when
the dimensions are unchanged; the cache helper updates the bit and the cached
size only after issuing `glViewport` (section 9). The six-domain split is
described normatively in section 9.

### 0.8 Teardown decision tree

Teardown is fail-closed. It first asks whether the context can be made current
and whether the renderer is already latched; only an unlatched renderer on a
bound context runs GL cleanup. That cleanup is gated by bounded error drains: a
preflight drain before any teardown GL work, and a second drain after the
`glFinish` lifecycle barrier on the persistent ring. Any error seen by either
drain skips the remaining GL cleanup and goes straight to the platform leaf's
destroy. Every path ends in the platform context teardown.

```mermaid
%%{init: {'theme':'dark', 'themeVariables': {'background':'#0d1117','mainBkg':'#161b22','primaryBorderColor':'#30363d','lineColor':'#8b949e','textColor':'#e6edf3','primaryTextColor':'#e6edf3','clusterBkg':'#0d1117','clusterBorder':'#30363d','edgeLabelBackground':'#161b22'}}}%%
flowchart TB
  D0["zcsr_gl_destroy"] --> MC["zcsr_gl_make_current"]
  MC --> MCQ{"context made current"}
  MCQ -->|no| PD["zcsr_gl_platform_destroy: always runs"]
  MCQ -->|yes| RFQ{"render_failed set"}
  RFQ -->|yes| PD
  RFQ -->|no| PFD["preflight: bounded error drain"]
  PFD -->|any error| PD
  PFD -->|clean| PRQ{"inst_persist_ready"}
  PRQ -->|"no degraded ring"| DES["zcsr_gl_instanced_destroy<br/>zcsr_gl_core_destroy<br/>remaining module destroy paths"]
  PRQ -->|yes| FIN["glFinish<br/>the only glFinish in the module, lifecycle barrier"]
  FIN --> PFD2["bounded error drain again"]
  PFD2 -->|any error| PD
  PFD2 -->|clean| FENCE["delete every per-slot fence"]
  FENCE --> UNMAP["bind inst_vbo and unmap persistent mapping<br/>clear inst_persist_map"]
  UNMAP --> DES
  DES --> PD
  PD --> PT["platform context teardown<br/>unshared: WGL hShareContext NULL, GLX shareList NULL,<br/>EGL EGL_NO_CONTEXT (both leaves), Cocoa shareContext:nil"]
  PT --> DONE["renderer buffer cleared, caller may reuse or free it"]

  classDef target fill:#fbfbfb,stroke:#555,stroke-width:1px,stroke-dasharray:5 5,color:#111111
  classDef current fill:#ffffff,stroke:#222,stroke-width:1px,color:#111111
  class PFD,PFD2,FIN,FENCE,UNMAP target
  class DES,PD current
```

`glFinish` returns nothing and cannot attest to context health, which is why a
latched renderer or a failed `make_current` skips the whole cleanup sequence.
The preflight drain and the drain after `glFinish` are the second guard: any error
they report makes teardown skip the remaining GL work and go directly to platform
context teardown (section 8.8). Because the context is unshared on every leaf
that creates one — five leaf files across four platform families: WGL
`hShareContext = NULL`, GLX `shareList = NULL`, both EGL leaves
`EGL_NO_CONTEXT`, Cocoa `shareContext:nil` — platform context teardown reclaims
objects, mappings and sync names whenever GL cleanup was skipped.
`zcsr_gl_destroy` guards: it checks the
`zcsr_gl_make_current` result and `render_failed`, runs both bounded drains,
the single `glFinish` barrier, per-slot fence deletion and the persistent unmap,
runs module destroy paths only when `gl_cleanup` is true, and always calls
`zcsr_gl_platform_destroy` before clearing the renderer buffer.

| Case | GL calls during teardown | Context teardown | Reclamation |
|---|---|---|---|
| `make_current` fails | None | By `zcsr_gl_platform_destroy` | Context teardown |
| `render_failed` set | None | By `zcsr_gl_platform_destroy` | Context teardown |
| Unlatched, preflight drain reports any error | Preflight drain only; no further GL cleanup | By `zcsr_gl_platform_destroy` | Context teardown |
| Unlatched, persistent ring, drain after `glFinish` reports any error | Preflight drain, `glFinish`, second drain; no fence delete, unmap or module destroy | By `zcsr_gl_platform_destroy` | Context teardown |
| Unlatched, persistent ring, both drains clean | Preflight drain, `glFinish`, second drain, delete fences, unmap, delete objects | By `zcsr_gl_platform_destroy` | Explicit release, then context teardown |
| Unlatched, degraded ring, preflight drain clean | Preflight drain, delete objects only; no map or fences | By `zcsr_gl_platform_destroy` | Explicit release, then context teardown |

### 0.9 Contract coverage

The contract states three concrete properties: a thin backend with a published
boundary, explicit lifecycle and failure domains, and deterministic acceptance
criteria.

| Concern | Mechanism in this contract | Section |
|---|---|---|
| Entry resolution separate from capability | Address asked by name alone; capability by core version, extension or probe; API family first | 2, 2.1, 4, 6 |
| Entry-point tiers | Frozen floor, module-required, engine optional; tier decided by missing-behaviour | 3 |
| ABI | Exact GL types and the project calling convention; function-pointer resolver, no byte copy between typed pointers | 5 |
| Context lifecycle | Bootstrap and backend resolution groups; backend entries re-resolved per creation; one renderer per process | 7.1, 7.2 |
| Object size and ownership | Tail-appended fields, static assert, `zcsr_gl_renderer_bytes_required`, caller-owned aligned buffer | 7.3 |
| Persistent ring admission | Nine conditions, three exits, degrade named for two rows only | 8.1, 8.1.1, 10 |
| Synchronisation and failure domain | Per-slot fence ring, diagnostic fence protocol, latch with no in-place recovery | 8.3 to 8.6 |
| Bounded arithmetic | Build-time stride ceiling, three bounds, three contract checks, overflow-free comparisons | 8.7 |
| Observable accounting | `stat_inst_map_writes`, `stat_inst_upload_calls`, `stat_inst_upload_bytes` counted in the update branch | 8.7 |
| Teardown | `make_current` and latch guards, single `glFinish`, unshared context reclamation | 8.8 |
| State cache | Six independent validity bits, explicit invalidation on external passes and object lifetime | 9 |
| Acceptance criteria | Acceptance matrix covering load, diagnostic reuse, failures, degraded backends, teardown | 11 |
| Invariants | Eleven invariants that hold across every path | 12 |

### 0.10 How to read this with the contract

| Figure | Subject | Contract sections |
|---|---|---|
| 1 | Layering and ownership | 2, 2.1, 3, 4, 6, 7.2, 7.3, 9, 8.8 |
| 2 | Renderer creation and ring admission | 2.1, 6, 7.1, 7.2, 7.3, 8.1, 10 |
| 3 | Persistent ring memory and cursor layout | 8.1, 8.1.1, 8.2, 8.3, 8.5, 8.7 |
| 4 | Slot states and the latch | 8.2, 8.3, 8.4, 8.6 |
| 5 | Batch submission guard chain | 8.3, 8.4, 8.6, 8.7, 8.5 |
| 6 | Six-domain state cache | 9 |
| 7 | Teardown decision tree | 8.6, 8.8, 7.2 |
| 8 | Contract coverage | All |

Reading order: figure 1 for the boundary, figure 2 for what a renderer is and
when the persistent ring is admitted, figures 3 to 5 for the ring's memory,
states and guards, figure 6 for the state cache, figure 7 for how every failure
ends; section 11 lists acceptance criteria for each figure.

## 1. Vocabulary

| Term | Meaning here |
|---|---|
| entry point | A named GL function. Resolved by name, per context. |
| extension | A capability the driver advertises independently of the context's core version. |
| core version | A guarantee that the commands and their semantics belong to the core API. Not an authorization list, and not a substitute for the address check. |
| capability gating | Choosing a code path at run time from resolved entry points, context version and advertised extensions. An engine policy; GL provides no such facility. |
| object-model gate | Whether the context's state machine contains the objects a capability needs. |
| shading-language gate | Whether the declared `#version` accepts the syntax a capability needs. |

## 2. Two questions, never one

1. **Address.** Is this name resolvable? Answered by the name alone. The version
   number does not participate in symbol resolution: `glBufferStorage` is looked
   up by the same string in a 3.3 context and in a 4.6 context.
2. **Capability.** Is this feature supported? Answered by whichever source the
   spec designates:
   - the core version, when the feature has been promoted to core;
   - the extension list, when the feature is extension-provided;
   - a resource probe, where support depends on the format or on driver limits.

A version number therefore guarantees, it does not authorize: `GL 3.3 core` means
the 3.3 names are present, not that later names are forbidden. And a feature that
has been promoted to core must **not** be gated on its pre-promotion extension
name still appearing in the extension string — a driver is not obliged to keep
advertising `GL_ARB_buffer_storage` in a 4.4+ context.

The three gates are independent. An entry point can resolve while the object
model lacks the objects, and both can hold while the shading language rejects
the syntax. Every bridged entry point names which gates it needs. Each optional
capability must list its applicable core-version, extension, object-model,
shading-language and resource-probe requirements; resolving its entry points alone
never admits the capability.

### 2.1 How to ask

- **API family first.** Parse `GL_VERSION` for the string `OpenGL ES`. This is
  required rather than lazy: in a GLES 2.0 context `GL_MAJOR_VERSION` is not a
  valid enum, and querying it raises `GL_INVALID_ENUM`. The family decides which
  of the remaining questions are legal to ask.
- **Core version next.** Once the family is known and the context is at least
  3.0, read `GL_MAJOR_VERSION` / `GL_MINOR_VERSION` as the version source. Do
  not parse vendor suffixes out of the version string. The platform layer plus
  the actual-context validation below refuse to return a context below the GL
  3.3 / GLES 3.0 floor, so both queries are legal once the family is known —
  that refusal, not this chapter, is what makes the chain sound.
- **Extensions by index.** In a core profile, `glGetString(GL_EXTENSIONS)` is an
  invalid enum; use `GL_NUM_EXTENSIONS` plus `glGetStringi(GL_EXTENSIONS, i)`.
  On GLES, where there is no core profile, the legacy `GL_EXTENSIONS` string
  query remains valid for the current context. `glGetStringi` has one unified
  source for every platform: the GLAD core entry, or a single per-context local
  slot populated once after the final context is current; no platform-specific
  independent underlying lookup is permitted.
- **Formats by probe.** Where the spec makes support implementation-dependent
  (float colour attachments, depth formats), create the real object and check
  completeness. An advertised extension indicates intent, not the
  specific format a pipeline needs.

#### Actual-context validation

After the final context is current and the GLAD base entries have loaded, and
before GPU capability probing or any module initialization, a module-internal
validation function (no public API) runs. Its verdict is a creation gate: a
failing context never reaches capability detection or module init, and renderer
creation fails.

- **Family from `GL_VERSION`, checked against the platform's expectation.** A
  `GL_VERSION` string beginning with `OpenGL ES ` is GLES; any other string is
  Desktop GL. The actual family must equal the family the platform leaf
  requested: Android EGL requests GLES; WGL, GLX, Wayland EGL and Cocoa request
  Desktop GL. A mismatch fails creation. If the family cannot be established,
  validation fails; it never guesses the family from compile-time platform
  macros.
- **Version from `GL_MAJOR_VERSION` / `GL_MINOR_VERSION`.** Once the family is
  confirmed and the context is at least 3.0, the actual major/minor version is
  read from `GL_MAJOR_VERSION` and `GL_MINOR_VERSION`; string parsing is not
  the primary version path. Failed queries fail validation.
- **Desktop GL requirements.** `GL_CONTEXT_PROFILE_MASK` must contain
  `GL_CONTEXT_CORE_PROFILE_BIT` and must not contain
  `GL_CONTEXT_COMPATIBILITY_PROFILE_BIT`; the GLSL version must be >= 3.30;
  the actual version must meet the platform minimum — WGL, GLX and Wayland EGL
  >= 3.3, Cocoa >= 4.1. Cocoa requests a 4.1 Core profile and uses only the
  shared Desktop GL 3.3 / GLSL 3.30 subset.
- **GLES requirements.** GLES never queries Desktop profile state. It requires
  actual GLES >= 3.0 and GLSL ES >= 3.00.
- **Capability flags and shader proof.** `cap_core_33` / `cap_gles3` must agree
  with validation and actually gate creation: a failing capability gate blocks
  renderer creation rather than being ignored. Successful real shader compile
  and link during module initialization remains the final proof of the
  shading-language gate.
- **Failure handling.** Validation failure is classified and logged through the
  internal failure taxonomy of section 10.4; it performs no module GL destroy,
  reclaims all platform resources and leaves no current context behind.

## 3. Entry-point tiers

| Tier | Owner | On missing | May grow the floor |
|---|---|---|---|
| Frozen floor | backend | context creation fails | it *is* the floor |
| Module-required | owning `zcsr_glrender` module | that module's init fails; the rest of the renderer is unaffected | no |
| Engine optional | `zcsr_glrender` | documented fallback | no |
| Downstream | game code | downstream defect | no |

The frozen floor is still exactly the set loaded by `ZCSR_LOAD` in the vendored
loader, and it may not grow; a missing `ZCSR_LOAD` entry fails renderer creation.

Rationale, stated as a mechanism rather than a preference: `ZCSR_LOAD` expands
to `if (!glad_##name) return 0;`, so adding one name that any target platform
lacks destroys renderer creation on that platform. The desktop GL 3.3 queries
`glGetQueryObjectiv` and `glGetQueryObjectui64v` are not GLES core (GLES core
has `glGetQueryObjectuiv`; the Android GPU timer uses
`GL_EXT_disjoint_timer_query`'s `glGetQueryObjectuivEXT` and
`glGetQueryObjectui64vEXT`, resolved through the platform resolver), so under
`__ANDROID__` they are excluded from the Android frozen floor and loaded with
`ZCSR_LOAD_SOFT`; Desktop platforms still load them with `ZCSR_LOAD`.
`ZCSR_LOAD_SOFT` must not be used for any cross-platform/GLES common floor name.

A name being absent from the vendored loader does **not** make it optional. The
tier is decided by what happens when it is missing, not by which header declares
it.

Module-required is the tier for an entry point that one module cannot work
without while the rest of the renderer is indifferent:

| Entry | Module | Requirement |
|---|---|---|
| `glUniformMatrix4fv` | 3D | GL 2.0 core; resolved once during module init, never through the resolver on every draw; its absence fails 3D init and must not fail 2D or context creation |
| `glVertexAttribIPointer` | COMPACT instanced | absent → COMPACT init fails; FULL / POS_UV are unaffected |

The distinction matters because both of those are older than the floor and would
be trivially satisfied by any conforming 3.3 driver. Treating them as engine
optional would degrade silently; treating them as frozen floor would fail context
creation for a 2D-only build.

## 4. Bridge form

Every bridged entry point is a resolution, a slot, and a declared missing-behaviour.

```c
/* one generic function-pointer type for every resolver, §5 */
typedef void (GLAPIENTRY *zcsr_gl_proc)(void);
zcsr_gl_proc zcsr_gl_resolve(const char* name);      /* implemented per platform leaf */

typedef void (GLAPIENTRY *zcsr_pfn_buffer_storage)(GLenum, GLsizeiptr, const void*, GLbitfield);
static zcsr_pfn_buffer_storage z_buffer_storage;

z_buffer_storage = (zcsr_pfn_buffer_storage)zcsr_gl_resolve("glBufferStorage");
if (!z_buffer_storage) { /* classified missing-behaviour */ }
```

Rules:

1. Exact GL types and the project's calling-convention macro. Never omit it.
2. One owner per slot. Slots live in the module that consumes them, not in a
   global table.
3. Resolution happens after the final context is current, during module init
   (§7). Core entries already loaded by the GLAD loader are called directly and
   must not invoke `zcsr_gl_resolve` per draw or per query; `glUniformMatrix4fv`
   is resolved once at module init (or taken from the GLAD core entry), and
   `glGetStringi` uses the unified source of §2.1. A draw-path
   `if (!fn) resolve()` is allowed only for a module-local optional slot with a
   tried flag so a missing entry is not re-queried every frame.
4. The missing-behaviour is decided when the slot is added, not at the call
   site: required → init fails; degradable → documented fallback path; optional
   → feature disabled.
5. **No byte copy between differently-typed pointers.** The resolver returns a
   generic function pointer; the module converts it once, by cast, to the exact
   slot type. The interface `zcsr_gl_load_proc(void* dst, size_t dst_size, ...)`
   and its `memcpy` of `min(dst_size, sizeof raw)` are replaced by this rule, not
   wrapped by it: a truncated copy of a function address is the failure mode the
   rule exists to prevent.
6. Every slot is re-resolved on each renderer creation (§7).

## 5. ABI

```c
typedef void*     (GLAPIENTRY *zcsr_pfn_map_buffer_range)(GLenum, GLintptr, GLsizeiptr, GLbitfield);
typedef void      (GLAPIENTRY *zcsr_pfn_buffer_storage)(GLenum, GLsizeiptr, const void*, GLbitfield);
typedef GLboolean (GLAPIENTRY *zcsr_pfn_unmap_buffer)(GLenum);
typedef void      (GLAPIENTRY *zcsr_pfn_vertex_attrib_i_pointer)(GLuint, GLint, GLenum, GLsizei, const void*);
typedef GLsync    (GLAPIENTRY *zcsr_pfn_fence_sync)(GLenum, GLbitfield);
typedef GLenum    (GLAPIENTRY *zcsr_pfn_client_wait_sync)(GLsync, GLbitfield, GLuint64);
typedef void      (GLAPIENTRY *zcsr_pfn_delete_sync)(GLsync);
typedef void      (GLAPIENTRY *zcsr_pfn_uniform_matrix4fv)(GLint, GLsizei, GLboolean, const GLfloat*);
```

The three synchronisation slot typedefs `zcsr_pfn_fence_sync`,
`zcsr_pfn_client_wait_sync` and `zcsr_pfn_delete_sync` are module-required slots
in the module slot set. Their signatures are fixed here and match the module slots:
`z_fence_sync` (`GLsync (GLAPIENTRY *)(GLenum, GLbitfield)`),
`z_client_wait_sync` (`GLenum (GLAPIENTRY *)(GLsync, GLbitfield, GLuint64)`) and
`z_delete_sync` (`void (GLAPIENTRY *)(GLsync)`). There is no
flush-mapped-buffer-range typedef or slot in this ABI.

- `GLintptr` and `GLsizeiptr` are GL-defined pointer-width integer types.
  `GLintptr` represents signed buffer offsets. `GLsizeiptr` represents buffer
  sizes and ranges, which must be non-negative. Use these exact GL typedefs in
  every function-pointer signature. Do not substitute `long long` or `size_t`.
  `long long` may be wider than the GL types on a 32-bit build. `size_t` may have
  the same width, but it is unsigned and is not the declared GL parameter type.
  Matching width alone does not make it a correct function-pointer prototype.
  Before converting a `size_t` allocation, offset or length into `GLintptr` or
  `GLsizeiptr`, verify that the value fits the destination GL type.
- `glUnmapBuffer` returns `GLboolean` (`unsigned char`), not `int`.
- The calling convention comes from the project's GL header and is never written
  by hand. On Win32 x86 the project macro expands to `__stdcall`. Win64 has only
  the single Microsoft x64 ABI; `__stdcall` is accepted and ignored by the
  compiler, so the macro text does not need to be empty.
- ISO C does not guarantee that object pointers and function pointers have the
  same size or representation. The resolver therefore returns a **function**
  pointer type. WGL, GLX and EGL already return function pointers. The macOS leaf
  performs the `dlsym` conversion inside the leaf, where POSIX permits it.
- Converting a function pointer to another function pointer type and calling it
  through the correct type is defined; that is the idiom used here and by the
  loader ecosystem. Converting through `void*` is not.
- `glUniformMatrix4fv` is in this list because §3 makes it required for 3D. It is
  bridged, and its absence fails 3D initialisation. The 2D path must not depend
  on it.

## 6. Platform resolution

| Platform | Resolver | Fallback |
|---|---|---|
| WGL | `wglGetProcAddress` | `GetProcAddress(GetModuleHandleA("opengl32.dll"), name)` |
| GLX | `glXGetProcAddressARB` | none needed |
| Android EGL (`glrender_platform_egl.c`) | `eglGetProcAddress` | core GLES entry points from the client library (`libGLESv3.so`, falling back to `libGLESv2.so`) when EGL < 1.5 without `EGL_KHR_get_all_proc_addresses` |
| Wayland EGL (`glrender_platform_egl_wayland.c`) | `eglGetProcAddress` | core Desktop GL entry points from the Desktop GL client library (`libGL.so.1` and its resolver) when EGL < 1.5 without `EGL_KHR_get_all_proc_addresses`; never from a GLES client library |
| Cocoa | `dlsym(RTLD_DEFAULT, name)` | none needed |

WGL rejects `NULL`, `1`, `2`, `3` and `(PROC)-1` before trying the module
fallback. Some drivers return those values instead of `NULL`; calling them jumps
to address 1.

EGL caveat: `eglGetProcAddress` is only guaranteed to reach client-API core
functions from EGL 1.5, or earlier with the all-addresses extension. On older
EGL, resolve core entries from the matching client library: GLES for the
Android EGL leaf, Desktop GL for the Wayland EGL leaf. EGL is a window-system
API, not an API-family classifier: the Wayland EGL leaf creates Desktop OpenGL
contexts and must never be classified as GLES just because it uses EGL. And in
all cases a non-NULL address proves only that the driver exports the function,
never that the current context supports the feature — that is §2's second
question, asked separately, with actual-context validation in §2.1.

Each platform has exactly one resolver function. The loader callback and the
module bridge both call it. Two independent implementations of the same lookup
are a defect.

## 7. Context lifecycle

### 7.1 Two resolution groups

| Group | Resolved when | Contents |
|---|---|---|
| Bootstrap | after a temporary legacy context is current, before the final context exists | `wglCreateContextAttribsARB`; `wglChoosePixelFormatARB` only for an advanced pixel-format path on a separate bootstrap window — not required by the traditional PFD path |
| Backend | after the final context is current | every slot in §8.1 and §5 |

The two groups exist because of a chicken-and-egg problem on WGL: creating a
modern core context requires entry points that only exist once *some* context is
current. Bootstrap entries are resolved after a temporary context becomes current,
and they are associated with the WGL implementation and pixel-format environment
from which they were obtained. They are not part of a renderer's slot set. Caching
them for the process lifetime is valid only while that environment and the address
validity it confers remain unchanged; if a later renderer creation uses a different
WGL implementation or an incompatible pixel-format environment, Bootstrap entries
must be resolved again from a valid temporary current context. Backend entries are
always re-resolved per §7.2.

### 7.2 Re-resolution

The published runtime contract is one renderer per process, not thread-safe.
That contract exists because the backend slots are translation-unit statics.

- Every backend slot is resolved after the final context is made current, during
  each renderer creation, overwriting whatever the previous renderer left.
- WGL entry addresses depend on the current context and pixel format. A stale
  address from a destroyed context is not assumed valid for a new one.
- Optional capability probe state belongs to the current renderer/context
  lifecycle and is re-resolved and re-probed on every renderer creation. A
  process-lifetime clip-control slot, a permanent clip-control probed flag, or
  any other process-level optional-feature cache is prohibited.
- `glUniformMatrix4fv` is resolved once at module init (or taken from the GLAD
  core entry) and never through `zcsr_gl_resolve` on every draw.
  `glGetStringi` uses the unified source of §2.1; a platform-specific
  independent underlying lookup (including a macOS special case) is prohibited.
- On teardown the slots may be left stale; the next creation overwrites them.

### 7.3 Renderer object size

The persistent ring and the six-domain cache add fields to
`struct zcsr_gl_renderer`. They are appended at the tail, and the following must
stay true together:

- The `_Static_assert(sizeof(struct zcsr_gl_renderer) <= ZCSR_GL_RENDERER_BYTES)`
  in `glrender.c` continues to pass; it is the mechanism that catches growth.
- `zcsr_gl_renderer_bytes_required()` reports the actual requirement and matches
  the struct. **That** is the number a caller must meet; `zcsr_gl_create` accepts
  any buffer at least that large and returns NULL otherwise.
- `ZCSR_GL_RENDERER_BYTES` is 16 MiB and is a **reservation ceiling, not a
  minimum** — the phrase is the header's own. Its job is to bound static and
  arena storage, and a check that asserts "caller passes at least this" is wrong.

Appending fields is **source-level** compatibility only. A caller compiled
against an older header with a smaller allocation is not safe, and no binary
compatibility is promised for a renderer object.

Size is not the only requirement. The buffer must be aligned for
`struct zcsr_gl_renderer`, at least `_Alignof(struct zcsr_gl_renderer)`. Memory
from `malloc` / `calloc` provides fundamental alignment and is sufficient only
when `_Alignof(struct zcsr_gl_renderer) <= _Alignof(max_align_t)`; a build that
relies on general-purpose aligned allocation may assert:

```c
_Static_assert(_Alignof(struct zcsr_gl_renderer) <= _Alignof(max_align_t),
               "renderer alignment exceeds malloc alignment");
```

If the structure ever has extended alignment, the caller must use an aligned
allocation that satisfies `_Alignof(struct zcsr_gl_renderer)`. A raw
`unsigned char[]` or a slice of a larger arena does not acquire that alignment
by accident; its start address must be aligned explicitly.

`zcsr_gl_create` rejects an undersized buffer and returns NULL. It still does
**not** check the address: alignment is a caller precondition, unchecked at run
time, so a misaligned buffer is undefined behaviour rather than a clean failure.
The public header states this precondition; section 7.3 restates it
normatively. The read-only predicate `zcsr_gl_renderer_failed` does not affect
the renderer object size contract.

## 8. Persistent-mapped instance ring

### 8.1 Admission

All nine conditions must hold before `inst_persist_ready = true`:

| # | Condition |
|---|---|
| 1 | Desktop: `GL_VERSION` >= 4.4 **or** `GL_ARB_buffer_storage` advertised. GLES: `GL_VERSION` >= 3.1 **and** `GL_EXT_buffer_storage` advertised |
| 2 | `glBufferStorage` / `glBufferStorageEXT` resolved |
| 3 | `glMapBufferRange` resolved |
| 4 | `glUnmapBuffer` resolved |
| 5 | `glFenceSync` resolved |
| 6 | `glClientWaitSync` resolved |
| 7 | `glDeleteSync` resolved |
| 8 | storage creation raised no GL error, and the mapping returned non-NULL |
| 9 | the platform matrix in §10 admits persistent mapping for this context |

Condition 1 has two forms for a reason: on desktop the feature is core from 4.4,
so a core context qualifies without the pre-promotion extension string; on GLES
the feature exists only as an extension, so the string is the only indication.
The entry points in conditions 2–7 are checked in both cases regardless — a
version or an extension proves the feature, never the address.

Condition 9 is a veto, not another source of indication: §10 may refuse a context
that satisfies conditions 1–8, and may never admit one that fails them.

GLES persistent-ring admission requires all of the following: OpenGL ES version
>= 3.1; `GL_EXT_buffer_storage` advertised; the required `glBufferStorageEXT`
entry point resolves; all remaining persistent-ring capability and platform-veto
checks pass. OpenGL ES 3.0 remains supported by the renderer but must use the
`GL_DYNAMIC_DRAW` path. The engine's GLES 3.0 baseline is unchanged.

Coherent-only scope: the nine conditions apply only to the current coherent
persistent ring. Non-coherence is not a tenth condition and does not expand
admission. The current ring requires `GL_MAP_COHERENT_BIT` and issues no flush call;
§5 adds no module-local flush typedef, slot or function pointer. A non-coherent
variant is a separate design that
requires `glFlushMappedBufferRange` and `GL_MAP_FLUSH_EXPLICIT_BIT` (without
`GL_MAP_COHERENT_BIT`); the nine conditions do not imply it.

Failure is classified before it is acted on. "Unsupported" and "failed" are not
the same outcome.

| Outcome | Meaning | Action |
|---|---|---|
| condition 1 or condition 9 fails | the driver or context does not offer the feature, or the platform policy vetoes it | degrade to the `GL_DYNAMIC_DRAW` ring |
| one or more of conditions 2–7 fail, condition 1 having passed | a required entry point did not resolve — a resolver or implementation inconsistency, not a core feature or extension being unsupported | record the missing entries and degrade to the `GL_DYNAMIC_DRAW` ring |
| any creation-stage call raises `GL_OUT_OF_MEMORY` | terminal resource failure; GL state is not trustworthy after this error | fail renderer creation; after logging, zero GL calls and no module GL destroy; destroy the unshared context via `zcsr_gl_platform_destroy`, return NULL |
| any creation-stage drain returns `GL_CONTEXT_LOST` (0x0507) or exhausts its error bound | terminal: the context is unusable or does not drain | fail renderer creation; after logging, zero GL calls and no module GL destroy; destroy the unshared context via `zcsr_gl_platform_destroy`, return NULL |
| any other GL error from a creation-stage call | wrong flag combination, wrong ABI, or a driver defect; the ring cannot tell these apart | fail renderer creation and log every code; no module GL cleanup; never mask it as "unsupported" |
| mapping returns NULL with no error recorded | unreachable per spec — a failed map raises an error — so the error discipline itself is broken | fail and log rather than continue with an unexplained NULL |

`degrade` names the first two rows and nothing else: every other row fails
renderer creation. The two outcomes never share a code path. The persistent
setup, the degraded `GL_DYNAMIC_DRAW` ring and the plain `GL_DYNAMIC_DRAW` ring
are each mandatory once their phase is reached; a failure in any of them is a
creation failure, not an "unsupported" degrade.

Creation-stage error discipline is normative. `glGetError` is context-wide,
sticky and clears one flag per call, so both leftover and queued errors must be
handled explicitly. A module-private constant in `glrender_gl.h`,
`#define ZCSR_GL_CONTEXT_LOST 0x0507u`, is matched by value; recognition is not
gated on the platform header defining `GL_CONTEXT_LOST` or
`GL_CONTEXT_LOST_KHR`, and does not require robustness. It is recognized only
inside creation-phase `glGetError` drains. The numeric 0x0507 check recognizes
`GL_CONTEXT_LOST` when the implementation reports it. It does not request a
robustness context, enable reset notification, or guarantee that a baseline
GL 3.3 / GLES 3.0 context will report graphics resets.

```c
#define ZCSR_GL_CONTEXT_LOST 0x0507u          /* glrender_gl.h, module-private */
#define ZCSR_GL_ERROR_DRAIN_MAX 16u

typedef struct zcsr_gl_error_report {
    bool any;
    bool out_of_memory;
    bool context_lost;
    bool drain_exhausted;
} zcsr_gl_error_report;

static zcsr_gl_error_report drain_errors(const char* phase)
{
    zcsr_gl_error_report rep = { false, false, false, false };
    unsigned n;
    for (n = 0; n < ZCSR_GL_ERROR_DRAIN_MAX; ++n) {
        GLenum e = glGetError();
        if (e == GL_NO_ERROR) return rep;
        rep.any = true;
        ZCSR_LOG_ERROR("glrender", "%s: GL error 0x%04x", phase, (unsigned)e);
        if (e == GL_OUT_OF_MEMORY) {
            rep.out_of_memory = true;
            return rep;
        }
        if (e == ZCSR_GL_CONTEXT_LOST) {
            rep.context_lost = true;
            return rep;
        }
    }
    rep.drain_exhausted = true;
    ZCSR_LOG_ERROR("glrender", "%s: GL error drain exhausted after %u codes",
                   phase, ZCSR_GL_ERROR_DRAIN_MAX);
    return rep;
}

zcsr_gl_error_report rep = drain_errors("glBufferStorage");
if (rep.any) { zcsr_gl_platform_destroy(r); return NULL; }
```

Creation phases are fixed:

| Phase | Calls covered | Failure handling |
|---|---|---|
| 1 pre-drain | drain before any ring GL call | a non-terminal code is logged and cleared, then creation continues; a terminal code (OOM, 0x0507, drain exhausted) fails before the first ring GL call |
| 2–5 persistent | `glGenBuffers`, `glBindBuffer`, `glBufferStorage`, `glMapBufferRange` | any error fails creation; a NULL mapping without an error also fails |
| 6–9 degrade | delete the partial buffer, `glGenBuffers`, `glBindBuffer`, `glBufferData` | any error fails creation |
| 10–12 plain | `glGenBuffers`, `glBindBuffer`, `glBufferData` | any error fails creation |

A terminal condition (`out_of_memory`, `context_lost`, or `drain_exhausted`) is
recorded and logged, then zero GL calls are made — including no `glGetError`,
`glDelete*`, `glFinish`, `glUnmapBuffer` or `glDeleteSync` — and no module
GL-object destroy path is called. The renderer-owned unshared context is
destroyed through `zcsr_gl_platform_destroy` and creation returns NULL. A
non-terminal error in the creation phase also fails renderer creation and takes
no module GL cleanup; the context is destroyed through the platform leaf.
These rules are normative: creation-phase drains exist, terminal failures make
no further GL call, and `zcsr_gl_create` destroys
the unshared context through `zcsr_gl_platform_destroy` and returns NULL without
any module GL destroy call.

On any degrade, `inst_persist_ready` stays false, the partially built buffer is
destroyed, and a fresh `GL_DYNAMIC_DRAW` ring is created. No state may exist
where the map pointer is non-NULL and `inst_persist_ready` is false.

`glBufferStorage` creates immutable storage. A failed persistent ring is never
converted back by calling `glBufferData` on the same object; the object is
deleted and a new one is created.

GLES note: `#version 300 es` is a shading language version, not a statement about
the context version. A 3.1 context may still compile 300 es shaders, and a 3.0
context never admits the persistent ring.

### 8.1.1 Storage and mapping flags

| Purpose | Desktop | GLES via `EXT_buffer_storage` |
|---|---|---|
| storage | `GL_DYNAMIC_STORAGE_BIT` `0x0100` \| `GL_MAP_WRITE_BIT` `0x0002` \| `GL_MAP_PERSISTENT_BIT` `0x0040` \| `GL_MAP_COHERENT_BIT` `0x0080` | `GL_DYNAMIC_STORAGE_BIT_EXT` \| `GL_MAP_WRITE_BIT` \| `GL_MAP_PERSISTENT_BIT_EXT` \| `GL_MAP_COHERENT_BIT_EXT` |
| mapping | `GL_MAP_WRITE_BIT` \| `GL_MAP_PERSISTENT_BIT` \| `GL_MAP_COHERENT_BIT` | `GL_MAP_WRITE_BIT` \| `GL_MAP_PERSISTENT_BIT_EXT` \| `GL_MAP_COHERENT_BIT_EXT` |

- The storage-permission bits requested by `MapBufferRange` — write, persistent
  and coherent — must each be present in the corresponding buffer-storage flags.
  Mapping-only control bits such as `MAP_FLUSH_EXPLICIT` have no corresponding
  storage flag and are specified only at map time; they must not be passed to
  storage creation. `DYNAMIC_STORAGE` is **storage-only** — it is never passed
  to `MapBufferRange`; its purpose is to permit `glBufferSubData` against immutable
  storage.
- `GL_MAP_WRITE_BIT` is core in GLES 3.0 and keeps its unsuffixed name. Among
  the storage and mapping flags listed in this table, only the persistent,
  coherent and dynamic-storage bits carry `_EXT` on the ES path; their numeric
  values are identical, which is why the local fallbacks in `glrender_gl.h` can
  serve both spellings. The map-time flush flag is `GL_MAP_FLUSH_EXPLICIT_BIT`
  without an `_EXT` suffix.
- `GL_DYNAMIC_STORAGE_BIT` is not required by the mapped-write path. It is
  retained because it also permits `glBufferSubData` against this object; drop it
  only after confirming no path does. It never re-permits `glBufferData`, which
  is invalid on immutable storage either way.
- Coherence means CPU writes to the mapped range are visible to GL commands
  issued afterwards, with no explicit flush and no `glMemoryBarrier` for that
  visibility. Coherence says nothing about exclusion: it does not stop the CPU
  from overwriting bytes the GPU is still reading. That is what the fence ring is
  for, and it is not optional.
- The coherent-only scope: the ring is admitted only when
  `GL_MAP_COHERENT_BIT` is included, and the ring issues no flush call.
  This is the state the §5 ABI describes; §5 adds no module-local flush typedef,
  slot or function pointer. A non-coherent variant is out of scope: no mapping
  flag, entry-point slot, typedef, function pointer or public API exists for it.
- For a non-coherent variant, both desktop `ARB_buffer_storage`
  and GLES `EXT_buffer_storage` require the same client-write path:
  1. Include `GL_MAP_FLUSH_EXPLICIT_BIT` in the `MapBufferRange` access flags, in
     addition to the write and persistent mapping flags — at map time only, never
     in `BufferStorage` flags.
  2. After writing a mapped range, call
     `glFlushMappedBufferRange(target, offset, length)` for the range written,
     before issuing commands that consume it.
  3. `GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT` (desktop) and
     `GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT_EXT` (GLES) do not replace that flush.
     The bit has one direction only, server to client: it establishes
     visibility of shader/server writes to client access. It is not a
     client-write-to-server path. Non-coherent client writes require the
     unsuffixed `GL_MAP_FLUSH_EXPLICIT_BIT` plus `glFlushMappedBufferRange`;
     the desktop barrier must not be written as a substitute for the flush.

Source-precedence note: The Khronos `glBufferStorage` reference-page
description contains a client-write statement that associates
non-coherent client writes with `GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT`. The
normative text of `GL_ARB_buffer_storage` Revision 25 and the OpenGL 4.6 Core
Specification §6.2 require a flush of the written range through
`FlushMappedBufferRange` for non-coherent client writes before subsequent GL
commands consume that data. `GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT` instead
establishes visibility of shader/server writes to client access to
persistent-mapped regions.

### 8.2 Slot state

Three groups of fields, and the group a field belongs to is part of its meaning:

```c
/* renderer-wide */
bool     render_failed;             /* latch, §8.6 */
bool     inst_persist_ready;        /* §8.1 */
bool     inst_skip_upload;          /* diagnostic draw, §8.5 */
bool     inst_diag_drew;            /* diagnostic reads awaiting a fence, §8.5 */
void*    inst_persist_map;
GLuint   inst_vbo;

/* per slot */
GLsync   inst_slot_fence[ZCSR_INST_PERSISTENT_SLOTS];

/* cursor — written only by ring_wrap and advance_frame, both §8.3 */
unsigned inst_slot;
size_t   inst_frame_off;
unsigned inst_wraps;
```

Creation postcondition: `zcsr_gl_create` zero-initializes the renderer buffer with
`memset(r, 0, sizeof(*r))`. Before any ring or cache operation the following
therefore hold: `render_failed`, `inst_persist_ready`, `inst_skip_upload` and
`inst_diag_drew` are false; `inst_persist_map` is NULL; `inst_vbo` is 0;
`inst_slot` is 0; `inst_frame_off` is 0; `inst_wraps` is 0; and every element of
`inst_slot_fence[]` is NULL. There is no in-place re-initialization; reusing the
renderer requires destroy and a fresh create.

| State | Condition | CPU may write |
|---|---|---|
| Free | fence NULL, slot is not `inst_slot` | start using it: write from offset 0 |
| Active | fence NULL, slot **is** `inst_slot` | append above `inst_frame_off` only |
| Pending | fence non-NULL, not yet waited on | no |
| Waiting | fence non-NULL, the last wait returned `GL_TIMEOUT_EXPIRED` | no |

`render_failed` is not a slot state. It is a latch over the whole renderer,
described in §8.6, and it overrides every row of the table above.

There is no separate "unsafe" slot state. The case "a fence should exist but
creation failed" is resolved by `render_failed` (§8.6), so such a state would be
unreachable and untestable.

The cursor and the per-slot fence answer different questions, and neither
substitutes for the other:

- `inst_slot` — which slot is active.
- `inst_frame_off` — how much of the active slot has been reserved this frame.
- `inst_slot_fence[s]` — whether the GPU has finished the commands previously
  submitted against slot `s`.

`fence == NULL` means "no outstanding fence". It never means "never used". A slot
in **Active** state has a NULL fence and may still have GPU work reading the bytes
it already holds; that is exactly why `inst_frame_off` exists and why it may only
grow. Resetting the offset on a NULL fence would overwrite live data.

### 8.3 Leave: record completion

```c
static bool ring_validate_cursor(zcsr_gl_renderer* r)
{
    unsigned slots;
    if (r->render_failed) return false;
    slots = (unsigned)zcsr_inst_slot_count(r);
    if (slots == 0 || r->inst_slot >= slots || r->inst_wraps >= slots ||
        (r->inst_persist_ready && slots != (unsigned)ZCSR_INST_PERSISTENT_SLOTS)) {
        r->render_failed = true;
        ZCSR_LOG_ERROR("glrender", "invalid ring cursor state");
        return false;
    }
    return true;
}

static bool ring_validate_slot(zcsr_gl_renderer* r, unsigned slot)
{
    unsigned slots;
    if (!ring_validate_cursor(r)) return false;
    slots = (unsigned)zcsr_inst_slot_count(r);
    if (slot >= slots) {
        r->render_failed = true;
        ZCSR_LOG_ERROR("glrender", "invalid ring slot argument");
        return false;
    }
    return true;
}

static bool inst_slot_leave(zcsr_gl_renderer* r, unsigned slot)
{
    GLsync next;
    if (!ring_validate_slot(r, slot)) return false;
    if (!r->inst_persist_ready) return true;
    next = z_fence_sync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    if (!next) {
        r->render_failed = true;
        ZCSR_LOG_ERROR("glrender", "glFenceSync returned NULL");
        return false;
    }
    if (r->inst_slot_fence[slot]) z_delete_sync(r->inst_slot_fence[slot]);
    r->inst_slot_fence[slot] = next;
    return true;
}
```

Both validators read the live `zcsr_inst_slot_count(r)` and apply one judgement to
the persistent ring and to the `GL_DYNAMIC_DRAW` ring alike. A fixed
`ZCSR_INST_PERSISTENT_SLOTS` must not be used as the bound for the dynamic ring,
whose slot count is `ZCSR_GL_INSTANCE_SLOTS` (8). `leave(0)` can be reached
from the diagnostic path while the active cursor is not slot 0, so
`inst_slot_leave` validates only that the target slot is in range; it does not
require `slot == inst_slot`.

`GL_SYNC_GPU_COMMANDS_COMPLETE` guarantees that the fence, and every command
before it in the same stream, has completed before it signals. A successfully
created newer fence therefore replaces the older one without waiting for it,
which is why the new fence is created before the old one is deleted: a creation
failure leaves the previous record intact instead of destroying the only record
of what the GPU may still be reading.

A creation failure is terminal, not retryable in place. `glFenceSync` reports
failure only by returning zero; the return value carries no cause, and a failed
sync object is not a sign that the stream is healthy. So the ring does not
reason about which error was raised — it stops, because without a fence there is
no proof about the slot and retrying in place cannot produce one.

Leave must be called **after** the last command that reads the slot and **before**
any later write to it. Defining the function is not sufficient; the call sites
are part of the contract:

| Event | Required action | Source locations per build |
|---|---|---|
| frame boundary (`advance_frame`) | `ring_validate_cursor(r)` first (it requires `slot_count > 0`); if it fails, or `render_failed` is already set: stop, issue no GL call, leave the cursor untouched. Otherwise if `leave(current)` fails: stop, keep the cursor, do not rotate. Otherwise: advance the slot, `inst_frame_off = 0`, `inst_wraps = 0` | 1, shared |
| in-frame capacity exhausted | `ring_wrap` (below): `leave(current)` → rotate → `inst_frame_off = 0` | 1 (generic or COMPACT) |
| diagnostic draw issued | bind slot 0's base, set `inst_diag_drew`; cursor untouched (§8.5) | 1 (generic or COMPACT) |
| first write to slot 0 after a diagnostic read | `leave(0)`, clear the flag, then the normal wait | inside `inst_slot_enter` (§8.4) |
| any mapped write | `enter(current)` before the write | 1 (generic or COMPACT) |
| plain `GL_DYNAMIC_DRAW` submit | return 0 immediately if `render_failed` | 1 (`plain_begin_state`) |
| entry of either batch helper | `ring_validate_cursor(r)` first (§8.7); return false on failure | 2 (generic, COMPACT) |

`advance_frame` must validate `slots > 0` before it computes `% slots`; a failed
validation leaves `inst_frame_off` and `inst_wraps` untouched. `advance_frame`
does not modify `inst_diag_drew`.

The last two rows exist because the latch must not be reachable only through
`inst_slot_enter`: the plain path never calls it, so a latched build would
otherwise keep drawing through that path.

`ring_wrap` is the only writer of `inst_slot` during a frame:

```c
static bool ring_wrap(zcsr_gl_renderer* r)
{
    unsigned slots;
    if (!ring_validate_cursor(r)) return false;
    slots = (unsigned)zcsr_inst_slot_count(r);
    if (r->inst_wraps >= slots - 1u) return false;   /* would reuse a slot already written by the normal ring upload path this frame */
    if (!inst_slot_leave(r, r->inst_slot)) return false;   /* latches on failure */
    r->inst_slot = (r->inst_slot + 1u) % slots;
    r->inst_frame_off = 0;
    ++r->inst_wraps;                                  /* reset by advance_frame */
    return true;
}
```

The wrap budget is `slot_count - 1`, not 1: the real invariant is that the normal
ring upload path never writes the same slot twice in one frame, because its draw
has already been issued and may still be in flight. With two slots that is a single
wrap; with four it is three. A diagnostic draw may read slot 0 without consuming
the wrap budget: it writes nothing to the ring, and it is the fence on slot 0
(§8.5) that guards a later write to it. If `leave` fails, the latch is set and no
rotation happens — the frame stops with the slot still owned by the GPU, rather
than pretending it was released.

The generic and COMPACT paths share `inst_vbo`, `inst_slot`, `inst_frame_off` and
`inst_persist_map`, so both must carry the same calls. One build contains one of
the two, and the frame-boundary site is shared.

Ordering within a slot switch:

```
previous slot:   issue the last draw that reads it
            inst_slot_leave(old)
switch
new slot:   compute the candidate offset
            inst_slot_enter(new)
            commit inst_frame_off
            write the mapped memory
            issue the draw
```

Precondition for all of it: fences, waits, mapped writes and draws for a renderer
happen on one current context, in one ordered command stream. Since the runtime
contract is one renderer and one context, the ring never crosses contexts. A
renderer that loses its context is destroyed and recreated; it is never
re-pointed at another context, and fence objects are never carried across.

### 8.4 Enter: wait before writing

```c
static bool inst_slot_enter(zcsr_gl_renderer* r, unsigned slot)
{
    GLsync f;
    GLenum st;
    if (!ring_validate_slot(r, slot)) return false;
    if (slot != r->inst_slot) {
        r->render_failed = true;
        ZCSR_LOG_ERROR("glrender", "enter target differs from active ring slot");
        return false;
    }
    if (!r->inst_persist_ready) return true;

    if (slot == 0 && r->inst_diag_drew) {    /* only a slot 0 write consumes it, §8.5 */
        if (!inst_slot_leave(r, 0)) return false;
        r->inst_diag_drew = false;
    }

    f = r->inst_slot_fence[slot];
    if (!f) return true;

    st = z_client_wait_sync(f, GL_SYNC_FLUSH_COMMANDS_BIT, GL_TIMEOUT_IGNORED);
    switch (st) {
    case GL_ALREADY_SIGNALED:
    case GL_CONDITION_SATISFIED:
        z_delete_sync(f);
        r->inst_slot_fence[slot] = NULL;
        return true;
    case GL_TIMEOUT_EXPIRED:
        return false;                        /* fence kept, slot untouched */
    case GL_WAIT_FAILED:
        r->render_failed = true;             /* latch, §8.6 */
        ZCSR_LOG_ERROR("glrender", "glClientWaitSync returned GL_WAIT_FAILED");
        return false;
    default:
        r->render_failed = true;             /* latch, §8.6 */
        ZCSR_LOG_ERROR("glrender", "glClientWaitSync returned unexpected status 0x%04x", (unsigned)st);
        return false;
    }
}
```

`inst_frame_off` belongs to the active slot, so only the current cursor slot may be
entered: a target that differs from `r->inst_slot` latches. The diagnostic read
path may still call `inst_slot_leave(r, 0)` while the cursor is elsewhere, but an
actual mapped write can only enter the current slot.

Same-frame diagnostic reuse is the deliberate exception to the normal wrap budget:
a write to slot 0 records a fence after the diagnostic reads, then waits for that
fence before overwriting slot 0. Normal ring reuse at a later frame boundary also
waits for the fence associated with the target slot; if the GPU is still using
that slot, the ordinary cross-frame enter can block as well. The wrap budget
prevents normal same-frame slot reuse; it does not promise that every cross-frame
enter is non-blocking. One fence covers all diagnostic reads issued before the
first subsequent slot-0 write. A timeout retains that fence; each later retry may
issue another ClientWaitSync against the same fence until it signals. The
optimization is that diagnostic reads are aggregated behind one fence per
diagnostic-read interval, not that every possible wait is guaranteed to occur only
once. Every other same-frame reuse is refused rather than waited on (§8.7).

Result handling is normative:

| Result | Fence | Write allowed | Slot state after |
|---|---|---|---|
| `GL_ALREADY_SIGNALED` | deleted | yes | Active |
| `GL_CONDITION_SATISFIED` | deleted | yes | Active |
| `GL_TIMEOUT_EXPIRED` | **kept** | no | Waiting |
| `GL_WAIT_FAILED` | **kept** | no | renderer failed |
| any other status | **kept** | no | renderer failed; status logged |
| fence NULL | — | yes | unchanged |

`GL_SYNC_FLUSH_COMMANDS_BIT` is always passed. This is an engine policy, not an
API requirement: with the bit set the implementation behaves as if `Flush` had
been issued on that context, so a fence created moments earlier in the same frame
can complete during the wait. Without it the call is still well defined, but an
unflushed fence may make no progress, and the wait then returns
`GL_TIMEOUT_EXPIRED` for as long as the command sits in the queue. Same-frame
waits are a normal case here, so the bit is unconditional.

`GL_TIMEOUT_IGNORED` is `0xFFFFFFFFFFFFFFFF` and means "no practical timeout".
This contract depends on the return codes above, not on whether an implementation
treats the value as a distinguished token or as an extremely large nanosecond
count — both readings produce the same required behaviour, and the
`GL_TIMEOUT_EXPIRED` row above stays reachable under either.

`glFinish` appears in exactly one place in this module: the teardown barrier of
§8.8. It is never part of the steady-state path, it is never the response to
`GL_TIMEOUT_EXPIRED` — a timeout says the GPU is still working, not that anything
is broken — and it is never a recovery step (§8.6).

### 8.5 Diagnostic read path

`zcsr_gl_set_instance_upload(r, false)` sets `inst_skip_upload`: on an admitted
persistent ring the batch is not uploaded, and the draw reads back what slot 0
already holds. That path issues GPU **reads** of slot 0 with no writes. Reads do
not conflict with reads, so no wait precedes the draw; a later write, however,
must not overwrite slot 0 while those reads are in flight.

The diagnostic draw therefore **binds slot 0's attribute base itself** and reads
from offset 0 of slot 0. It does not write `inst_slot`, `inst_frame_off` or
`inst_wraps`: those three are the ring cursor, §8.3 gives them exactly one writer
inside a frame, and a diagnostic read is not a slot handover. Forcing the cursor
to 0 instead would break that single-writer rule and make a slot 0 already used
this frame look free, so the wrap budget would stop describing which slots were
drawn from.

The attribute base is not part of the six-domain cache (§9), so no cache entry
records which slot's base is bound: every draw sets the base it needs, and the
diagnostic draw leaves no cached expectation behind.

Therefore:

1. Entering and leaving the diagnostic path changes no cursor field. Nothing is
   left, because nothing was taken.
2. After a diagnostic draw, set `inst_diag_drew`.
3. Only a write **to slot 0** — this frame or a later one — consumes the flag: it
   records a fence on slot 0 covering the diagnostic reads, clears the flag, then
   writes. §8.4 is that code, and no other write touches the flag.
4. `inst_diag_drew` is cleared only after the fence is recorded. Clearing it
   after a failed creation would lose the record — but that path latches the
   renderer anyway, so nothing else may write after it.
5. The flag exists only when `inst_persist_ready` is true. On a degraded backend
   (§10: macOS 4.1, GLES 3.0) `zcsr_gl_set_instance_upload(r, false)` is inert:
   the upload proceeds and no diagnostic state is produced or consumed, because
   there is no slot 0 to read back. The `FULL` / `POS_UV` plain path draws from an
   independent `GL_DYNAMIC_DRAW` buffer and never sets the flag either.

### 8.6 Failure is a latch, not a recovery

`GL_TIMEOUT_EXPIRED` and `GL_WAIT_FAILED` are different failures. A timeout says
the GPU is still working: keep the fence, skip the batch, try again next frame.
A wait failure says the sync object could not be waited on at all, and the spec
requires it to raise a GL error; there is nothing left to trust.

The ring therefore has no in-place recovery path. `render_failed` is a latch, set
by exactly three kinds of event and cleared by nothing:

| Event | Setting |
|---|---|
| `glFenceSync` returns NULL in `inst_slot_leave` | `render_failed = true`, logged |
| `glClientWaitSync` returns `GL_WAIT_FAILED` or any unrecognized status (the `default` branch) | `render_failed = true`, logged; an unexpected status is recorded with its value |
| a §8.7 contract check or a ring-state check fails — `stride` outside its ceiling; `inst_frame_off > slot_cap`; `slot_count == 0`; `inst_slot >= slot_count`; `inst_wraps >= slot_count`; a persistent ring whose `slot_count != ZCSR_INST_PERSISTENT_SLOTS`; an `enter` / `leave` slot argument outside the current slot count; or an `inst_slot_enter` target that differs from the current `inst_slot` | `render_failed = true`, logged as a broken invariant |

The read sites are the entry checks: `ring_validate_cursor` and
`ring_validate_slot` (§8.3), the first line of the §8.7 batch helper, and the
plain `GL_DYNAMIC_DRAW` submit path (§8.3 table). They are not restated here.
Once set, every draw returns "nothing submitted", every upload is refused, and the
owner destroys and recreates the renderer. The public read-only predicate is:

```c
bool zcsr_gl_renderer_failed(const zcsr_gl_renderer* r);
```

It returns true after `render_failed` has been set, and false for a NULL renderer.
It is read-only: it makes no GL call, does not clear the latch, and is not
in-place recovery. The owner uses it to decide whether to destroy and recreate
the renderer. The declaration is in `include/zcsr/gl_render.h` immediately after
`zcsr_gl_destroy`. A read of the predicate does not alter the renderer
object size contract (§7.3).

The alternative — drain the queue with `glFinish` and continue if the context
still answers — does not hold:

- `glFinish` returns nothing. It cannot attest that the context is alive, that
  the mapping is still valid, or that memory the GPU was reading is now safe.
- The `glGetError` that would follow it reads the error the failed call already
  raised, because the error flag is sticky. The check would fail every time, so
  the branch is dead code that claims to recover.
- `glFenceSync` reports failure only as a zero return, with no cause. If the cause
  was resource exhaustion, GL state is undefined by specification and no drain can
  settle it — so the argument does not depend on knowing the cause, only on the
  absence of a fence.

Failing closed costs one frame and a context rebuild. Writing into a ring whose
synchronisation just failed costs correctness, so the latch is the whole policy.

The teardown barrier of §8.8 is the module's only `glFinish` (§8.4), and it is not
a recovery step.

### 8.7 Capacity accounting, counters and submission

Three bounds and three contract checks. The ring is not a flat buffer: it is
`slots × slot_cap`, and each slot is drawn with its own attribute base, so a write
that crosses `slot_cap` does not merely scribble — it lands in the region the next
slot's draw is addressing. A bound refuses a batch and costs a frame; a contract
check latches the renderer and costs the renderer (§8.6). Both end the call with
`false`, so the latch, not the return value, is the difference (§12.8).

```c
if (!ring_validate_cursor(r)) return false;   /* broken cursor is a latch, not a refusal */

/* contract check: the stride the whole proof rests on is bounded at build time */
if (stride == 0 || stride > ZCSR_GL_MAX_INSTANCE_STRIDE) {
    r->render_failed = true;
    ZCSR_LOG_ERROR("glrender", "instance stride outside contract ceiling");
    return false;
}

/* bound 1: bounded before any arithmetic uses it */
if (count > (size_t)ZCSR_GL_MAX_INSTANCES) return false;

const size_t slot_cap = (size_t)ZCSR_GL_MAX_INSTANCES * stride;

/* contract check: an occupied offset past the slot is a state bug, not a wrap */
if (r->inst_frame_off > slot_cap) {
    r->render_failed = true;
    ZCSR_LOG_ERROR("glrender", "instance frame offset exceeds slot capacity");
    return false;
}

/* a zero-instance request is a successful no-op */
if (count == 0) return true;

const size_t need = count * stride;

/* bound 2: room inside this slot — not room somewhere in the ring */
if (need > slot_cap - r->inst_frame_off) {
    if (!ring_wrap(r)) return false;         /* bound 3: wrap budget, §8.3 */
}

const size_t frame_off = r->inst_frame_off;
const size_t offset    = (size_t)r->inst_slot * slot_cap + frame_off;

/* the slot must be writable before anything is committed */
if (!inst_slot_enter(r, r->inst_slot)) return false;

r->inst_frame_off = frame_off + need;        /* commit only now */
```

A zero-instance batch is a successful no-op: it does not wrap, does not enter a
slot, does not wait on a fence, does not compute an upload address, issues no
memcpy or draw call, and changes no counter. It also cannot produce an address
equal to the end of the ring allocation when the cursor sits in the last slot at
`inst_frame_off == slot_cap`.

The leading `ring_validate_cursor(r)` check cannot be left to `ring_wrap()`: when
the batch fits, `ring_wrap()` is never called, so an invalid cursor — on the
`GL_DYNAMIC_DRAW` path too — would otherwise reach the offset arithmetic unchecked.

`ZCSR_GL_MAX_INSTANCE_STRIDE` is the compile-time ceiling over every tier's
stride, and the build asserts it: the ceiling itself, then one assertion per
concrete tier. `ZCSR_GL_LAYOUT_STRIDE` is what `zcsr_tier_stride_bytes()` returns;
the record types are the engine-defined instance records. The macro is defined in
`glrender_internal.h` after the instance-record definitions, and
`ZCSR_GL_MAX_INSTANCES * ZCSR_GL_MAX_INSTANCE_STRIDE` is representable in
`size_t`; the assertions below guard each concrete tier.

```c
_Static_assert(ZCSR_GL_MAX_INSTANCES > 0,
               "the instance count ceiling must be non-zero");
_Static_assert(ZCSR_GL_MAX_INSTANCE_STRIDE > 0,
               "the instance stride ceiling must be non-zero");
_Static_assert(ZCSR_GL_MAX_INSTANCES <= SIZE_MAX / ZCSR_GL_MAX_INSTANCE_STRIDE,
               "one instance slot cannot be expressed in size_t");

/* one assertion per concrete tier */
_Static_assert(ZCSR_GL_LAYOUT_STRIDE <= ZCSR_GL_MAX_INSTANCE_STRIDE,
               "active tier stride exceeds the instance stride ceiling");
_Static_assert(sizeof(zcsr_gl_instance_plain) <= ZCSR_GL_MAX_INSTANCE_STRIDE,
               "plain tier record exceeds the instance stride ceiling");
_Static_assert(sizeof(zcsr_instance_pos_uv) <= ZCSR_GL_MAX_INSTANCE_STRIDE,
               "POS_UV tier record exceeds the instance stride ceiling");
_Static_assert(sizeof(zcsr_instance_compact) <= ZCSR_GL_MAX_INSTANCE_STRIDE,
               "COMPACT tier record exceeds the instance stride ceiling");
_Static_assert(sizeof(zcsr_gl_instance) <= ZCSR_GL_MAX_INSTANCE_STRIDE,
               "FULL tier record exceeds the instance stride ceiling");
```

Without those constants, `stride` is just a function return value and nothing
about `slot_cap` is provable.

- Bound 1 is not defensive padding, and it comes **before** `need` is computed.
  The staging array in front of the ring is
  `zcsr_instance[...][ZCSR_GL_MAX_INSTANCES]`, so an over-long batch corrupts
  static storage before it ever reaches the buffer; computing `count * stride`
  first would also let the product wrap and make bound 2 compare against garbage.
  The same bound must also be enforced before anything writes into a fixed-size
  staging array, not only inside the prepared helper: the helper's check is a
  second line of defence and cannot protect a staging array that the producer has
  already overrun. The producer splits or refuses the batch first, and only then
  fills the stage array of its tier.
- Bound 2 is written as `need > slot_cap - frame_off` rather than
  `frame_off + need > slot_cap` so the comparison cannot wrap.
- Bound 3 caps the wrap count at `slot_count - 1`. Going past it would rotate into
  a slot already written by the normal ring upload path this frame; its draw has
  been issued and may still be in flight, and `inst_slot_enter` would then block on
  `GL_TIMEOUT_IGNORED` for as long as the GPU needs. A wrap-induced wait is
  unbounded and buys nothing, so the batch is refused instead — refusing is a
  truncation; stalling is a hang. The diagnostic fence of §8.4 is not this case:
  it is created on purpose after the reads it covers, and the diagnostic reads of
  one diagnostic-read interval are aggregated behind that single fence. A timeout retains
  the fence, and each retry waits on the same fence again — the guarantee is one
  fence per diagnostic-read interval, not one wait per diagnostic draw.
- A batch with `need > slot_cap` can never be satisfied by wrapping at all; bound
  1 already refuses it.
- The three contract checks are not bounds: a batch that trips one — a stride
  outside its ceiling, an `inst_frame_off > slot_cap`, or an invalid cursor state
  (§8.3) — is never retried and never counted as a truncation (failure policy
  below). They latch and are logged (§8.6), because none of the three can come
  from a caller's batch; each comes only from a broken invariant, and a silent
  refusal would dress it up as ordinary capacity pressure for ever.
- Non-overflow is **proved by the guards, not re-checked at every expression**:
  the stride check and the build assertion give
  `slot_cap <= ZCSR_GL_MAX_INSTANCES * ZCSR_GL_MAX_INSTANCE_STRIDE <= SIZE_MAX`;
  bound 1 gives `need <= slot_cap`; the `frame_off > slot_cap` check pins the base
  of the induction and the wrap keeps `frame_off <= slot_cap`; so
  `offset < slot_count * slot_cap` and `frame_off + need <= slot_cap`. Relax any
  guard and the chain breaks — that is the cost of relaxing it, and the reason the
  guards sit where they do.
- The total allocation (`slot_count * slot_cap`) must be computed in a form that
  cannot overflow `size_t`, and must fit `GLsizeiptr`, before the storage call.

`inst_frame_off` is committed only after the slot is known writable. A failed
wait must not consume ring capacity.

Counters increment on the path of the operation they count, not at the call site
that requested it:

| Counter | Increment rule |
|---|---|
| `stat_inst_map_writes` | after a persistent mapped `memcpy` completes |
| `stat_inst_upload_calls` | after an instance-buffer `glBufferSubData` is issued |
| `stat_inst_upload_bytes` | after a real instance-data update completes — mapped `memcpy` on the persistent path, `glBufferSubData` on the DynamicDraw path — by the `need` bytes of that update |

`stat_inst_upload_bytes` counts bytes submitted through actual instance-buffer
update operations, not bytes skipped by diagnostic draws and not bytes belonging
to refused batches. Persistent path: increment after the mapped `memcpy`.
DynamicDraw path: increment after the `glBufferSubData` is issued. Diagnostic
read-only path: no increment. A refused batch: no increment. It is a count of the
bytes the CPU submitted to an update path, not of bytes the GPU has physically
transferred.

The counter rule above settles both accounting traps: a refused batch must not
inflate it, and a diagnostic draw that skips the upload must not reach the
counter. Counting inside each update path's own branch, after its submission,
guarantees this: a skipped upload never reaches a branch, and a refused batch
never reaches a branch.

Callers therefore keep only the submission accounting:

```c
if (!zcsr_gl_draw_instances_prepared(r, texture, src, n)) break;
submitted += n;
done      += n;
```

Failure policy, stated as public behaviour:

- A refused batch stops the loop for the rest of the frame. Later batches are not
  attempted, not counted, and not silently dropped.
- `submitted` and `done` advance only by submitted amounts. The function's return
  value therefore reports "fewer than requested", which is how the caller learns
  the remainder was not drawn.
- The remainder is re-submitted by the caller next frame. A refusal is a frame
  truncation, not an error the game must handle — unless `render_failed` is set,
  in which case the renderer is dead and the owner recreates it.
- No path may continue to the next batch after a refusal, and no counter may be
  incremented for a batch that was not submitted.
- A contract-check failure is the one case where `false` and the latch arrive
  together; what the caller then observes is §8.6's account, not this one.

#### Plain GL_DYNAMIC_DRAW ring boundary

This boundary is normative. The `FULL` / `POS_UV` plain tier uses its own
independent `plain_vbo` with `GL_DYNAMIC_DRAW` storage, separate from the
instanced ring and its `inst_vbo`. `plain_vbo` has eight slots
(`ZCSR_GL_INSTANCE_SLOTS = 8`), each
`ZCSR_GL_MAX_INSTANCES * sizeof(zcsr_gl_instance_plain)` bytes. A batch larger
than `ZCSR_GL_MAX_INSTANCES` is split into chunks of at most
`ZCSR_GL_MAX_INSTANCES`. `plain_slot` and `plain_frame_off` rotate and reset on
wrap; a wrap produces one `ZCSR_LOG_ONCE` warning. A mid-frame wrap may
overwrite a slot still in flight. The plain ring has no per-slot fence, no
`glClientWaitSync`, no GPU wait, and no no-tearing or no-overwrite guarantee. It
neither sets nor consumes `inst_diag_drew`. The §8.3 / §8.4 / §8.7 validators,
enter-wait, fence guard and wrap budget apply only to the instanced ring
(persistent and degraded), never to the plain ring. The plain tier remains
supported; the absence of overwrite safety is a §13 non-goal.

#### `inst_orphan` on the degraded instanced ring

`zcsr_gl_set_instance_orphan(r, enabled)` takes effect only on the degraded
instanced ring where `inst_persist_ready == false`. In that mode, before each
upload, it issues
`glBufferData(GL_ARRAY_BUFFER, slots * slot_cap, NULL, GL_STREAM_DRAW)` to
discard the whole store and the contents of all earlier slots. On the persistent
ring the toggle has no effect: the storage is immutable and is never reallocated.
It is not combined with the §8.5 diagnostic readback. `inst_orphan` is ordinary
renderer state, zero-initialized at creation; it adds no API and changes no
other behaviour.

### 8.8 Teardown

```c
const bool current = zcsr_gl_make_current(r);
bool gl_cleanup = current && !r->render_failed;   /* GL cleanup only when current and unlatched */
if (gl_cleanup) {
    zcsr_gl_error_report rep = drain_errors("teardown preflight");
    if (rep.any) {
        gl_cleanup = false;                        /* fail closed: no further GL calls */
    } else if (r->inst_persist_ready) {
        glFinish();                                /* lifecycle barrier, not frame sync */
        rep = drain_errors("teardown after glFinish");
        if (rep.any) {
            gl_cleanup = false;                    /* skip fence delete, unmap, module destroy */
        } else {
            for (i = 0; i < ZCSR_INST_PERSISTENT_SLOTS; ++i) {
                if (r->inst_slot_fence[i]) {
                    z_delete_sync(r->inst_slot_fence[i]);   /* delete before unmap */
                    r->inst_slot_fence[i] = NULL;
                }
            }
            if (r->inst_persist_map && z_persist_unmap) {
                glBindBuffer(GL_ARRAY_BUFFER, r->inst_vbo);
                z_persist_unmap(GL_ARRAY_BUFFER);
                r->inst_persist_map = NULL;
            }
        }
    }
    if (gl_cleanup) {
        /* then the module destroy paths: buffers, VAOs, programs */
        zcsr_gl_instanced_destroy(r);
        zcsr_gl_core_destroy(r);
        /* ...remaining module destroy paths... */
    }
}
zcsr_gl_platform_destroy(r);                       /* always runs */
```

The synchronisation entry points
`z_delete_sync`, `z_fence_sync` and `z_client_wait_sync` are part of the module
slot set. `zcsr_gl_destroy` checks the return value of
`zcsr_gl_make_current` and `render_failed`, runs the preflight drain, the
`glFinish` barrier and the second drain for the persistent ring, deletes the
per-slot fences, unmaps the persistent mapping and clears `inst_persist_map`,
runs module destroy paths only when `gl_cleanup` is true, and always calls
`zcsr_gl_platform_destroy` before clearing the renderer buffer.
`zcsr_gl_instanced_destroy` guards its own persistent unmap on a non-NULL
`inst_persist_map`, so the lifecycle unmap sets the field to NULL to prevent a
second unmap. `zcsr_gl_platform_destroy` supports partial initialization, is
idempotent, leaves no current context behind, and runs on every path.

Deleting a sync name does not wait for the GPU. Unmapping while the GPU still
reads is undefined. The current slot may never have been left, and a diagnostic
read may never have been fenced, so for an unlatched renderer teardown
synchronises unconditionally.

Teardown error-drain fail-closed steps:

1. After `make_current` succeeds and `render_failed` is false, run a bounded
   teardown preflight error drain.
2. If any GL error is reported, skip all remaining GL cleanup and proceed
   directly to `zcsr_gl_platform_destroy`.
3. If the persistent ring is ready, call `glFinish`, run the same bounded drain
   again, and if any GL error is reported skip fence deletion, unmapping and
   module GL destruction.
4. If that second drain is clean, delete every per-slot fence, unmap the
   persistent mapping, clear `inst_persist_map`, and run the module
   destroy paths. A degraded ring runs the module destroy paths only
   after the clean preflight.
5. `zcsr_gl_platform_destroy` always runs.

That sequence applies only to a renderer that has not been latched. Two cases
short-circuit it:

- `make_current` failed: no GL call is made at all — including `glFinish`,
  `glDeleteSync` and `glUnmapBuffer`. The platform context is torn down
  regardless.
- `render_failed` is already set: no cleanup relies on any GL operation, and the
  context is torn down directly. `make_current` succeeding proves only that the
  platform bound the context, not that the context is healthy, nor that
  `glFinish` can complete.

The renderer owns its context exclusively and shares it with nobody. Five
platform leaf files across four platform families create a context, and each
passes the non-sharing argument: WGL (`glrender_platform_wgl.c`) calls
`wglCreateContextAttribsARB(..., hShareContext = NULL, ...)`; GLX
(`glrender_platform_glx.c`) calls
`glXCreateContextAttribsARB(..., shareList = NULL, ...)`; the two EGL leaves
(`glrender_platform_egl.c` and `glrender_platform_egl_wayland.c`) pass
`EGL_NO_CONTEXT`; and Cocoa (`glrender_cocoa.m`) calls
`initWithFormat:shareContext:nil`. On the two EGL leaves, resource reclamation
when the context is destroyed follows EGL 1.5 §3.7.2: the context's resources
are marked for deletion, and shared objects are deleted only after every
context on the share list is destroyed. On WGL, GLX and Cocoa the corresponding
reclamation statement rests on those platforms' context-lifecycle APIs —
`wglDeleteContext` preceded by `wglMakeCurrent(NULL, NULL)`,
`glXDestroyContext`, and `NSOpenGLContext` detach and release
(`clearCurrentContext`, `setView:nil`, ARC release) — not on the EGL
specification. A context created with a non-sharing argument has no share group
to outlive it, so destroying it is a complete reclamation when GL cleanup was
skipped. Any share-group reclamation passes to the
share-group owner. `glFinish` is issued only on the persistent ring during
normal unlatched teardown, never on a degraded ring, never on a latched renderer
and never after a failed `make_current`; the `glFinish` / `glDeleteSync` /
`glUnmapBuffer` sequence is skipped in both short-circuit cases and whenever
either bounded drain reports an error.

## 9. Instanced state cache

Six domains, six validity bits. The cache mirrors state the module itself set;
it never assumes state that an external pass may have changed.

Creation postcondition: `zcsr_gl_create` zero-initializes the renderer buffer, so
all six validity bits (`st_vp_valid`, `st_program_valid`, `st_uview_valid`,
`st_vao_valid`, `st_tex0_valid`, `st_tex1_valid`) start false. While a validity
bit is false, the corresponding cached name or dimensions are meaningless and no
sentinel value is needed. There is no in-place cache re-initialization; a
recreated renderer starts from a fresh creation (destroy and recreate).

```c
bool   st_vp_valid;          int    st_cache_vp_w, st_cache_vp_h;
bool   st_program_valid;     GLuint st_cache_program;
bool   st_uview_valid;       int    st_uniform_view_w, st_uniform_view_h;
bool   st_vao_valid;         GLuint st_cache_vao;
bool   st_tex0_valid;        GLuint st_cache_tex0;
bool   st_tex1_valid;        GLuint st_cache_tex1;
```

Object names keep the GL type. A program, VAO or texture name is a `GLuint`;
storing it in `int` and comparing against the `GLuint` argument forces a signed
conversion on every check for no benefit. Dimensions stay `int` because that is
what `glViewport` and `GL_MAX_VIEWPORT_DIMS` use.

```c
void inst_cache_program(zcsr_gl_renderer* r, GLuint program,
                        int uni_view, int uni_tex, int uni_ramp)
{
    const bool same_program = r->st_program_valid && r->st_cache_program == program;
    const bool same_uview   = r->st_uview_valid &&
                              r->st_uniform_view_w == (int)r->width &&
                              r->st_uniform_view_h == (int)r->height;
    if (same_program && same_uview) return;

    if (!same_program) {
        glUseProgram(program);
        glUniform2f(uni_view, (float)r->width, (float)r->height);
        glUniform1i(uni_tex, 0);
        if (uni_ramp >= 0) glUniform1i(uni_ramp, 1);
        r->st_cache_program = program;
        r->st_program_valid = true;
    } else {
        glUniform2f(uni_view, (float)r->width, (float)r->height);
    }
    r->st_uniform_view_w = (int)r->width;
    r->st_uniform_view_h = (int)r->height;
    r->st_uview_valid = true;
}
```

Why six and not seven: uniform values are state of the program object. This
module keeps no per-program uniform snapshot; every program switch re-uploads all
engine uniforms, so a single `st_program_valid` is sufficient and a second
"uniforms valid" flag would carry no information. `u_view` is tracked separately
because it depends on the drawable size, not on program identity.

The two must not merge: drawable dimensions must not be folded into
`inst_cache_program`'s skip condition, and `st_cache_vp_w/h` must not be written
from the program path. A resize with an unchanged program must not re-issue
`glUseProgram` and every uniform, and the program path must not mark the
viewport mirror current without `glViewport` having been called for those
dimensions.
Actual-context validation (§2.1) runs before capability probing and is
independent of the six-domain cache.

Invalidation:

- `zcsr_gl_state_cache_invalidate` clears all six bits. Every pass inside
  `zcsr_glrender` that binds its own program, VAO, texture unit or viewport calls it
  before returning; that obligation is internal to the module.
- Any pass that changes the `GL_VIEWPORT` rectangle must clear `st_vp_valid`,
  regardless of whether the drawable dimensions changed. The cached engine
  viewport is canonical: `(0, 0, drawable_width, drawable_height)`. If the
  drawable dimensions change, `st_uview_valid` must also be cleared because
  `u_view` depends on those dimensions. The cache helper itself must update
  `st_vp_valid` and the cached width/height only after issuing the corresponding
  `glViewport` call. `st_vp_valid` stores only w/h, not x/y, so a pass that moves
  the viewport origin or sets a sub-rectangle without changing the dimensions must
  still clear it. When the finer distinction cannot be made, clear all six.
- Downstream code has no new obligation: it enters and leaves through
  `begin_state` / `end_state` and does not issue raw GL between them. If it ever
  does, it must call `zcsr_gl_state_cache_invalidate` before returning.
- `zcsr_gl_instanced_end_state` unbinds VAO 0 and records it as valid
  (`st_cache_vao = 0`, `st_vao_valid = true`), because that is the actual GL
  state, not an unknown one. The validity bit is set with the id.
- Object lifetime invalidates the mirror. A successful program relink clears `st_program_valid` and `st_uview_valid`, because the program's uniform state is reset. Deleting or recreating a cached program also clears `st_program_valid` and `st_uview_valid`: a recycled `GLuint` name must never be mistaken for the previous program object. Deleting or recreating a cached texture invalidates every texture-unit cache domain that may contain that object; when exact unit ownership is not tracked, clear both `st_tex0_valid` and `st_tex1_valid`. Deleting or recreating a cached VAO clears `st_vao_valid`. GL object names are recyclable: numeric equality alone does not establish object identity. A pass that changes an engine-managed sampler uniform, or the active program binding, clears `st_program_valid`; a pass that changes `u_view` clears `st_uview_valid`. When a pass changes several cached states, or the affected state is uncertain, call `zcsr_gl_state_cache_invalidate()` to clear all six domains.

Scope limit: these six domains are the only state this cache mirrors. Blend,
depth, cull, scissor, framebuffer binding, sampler objects, and VAO attribute
pointers are outside it. Absence from the cache is never proof that the state
is as desired — such state is set explicitly wherever it matters.

Active texture selection is not one of the six domains either. Every texture-cache
helper calls `glActiveTexture(GL_TEXTURE0)` for unit 0 or
`glActiveTexture(GL_TEXTURE0 + 1)` for unit 1 before it checks the cached binding
and before any cache-hit early return: a cached binding does not imply that its
unit is active. Any function that relies on a particular active unit afterwards
must establish it explicitly.

## 10. Platform capability matrix

### 10.0 Scope: this GL platform matrix vs. the Coordinator env×backend matrix

The deployment matrix in §10.1–§10.3 is internal to the GL backend: it states
which GL window/context API and GL floor each target platform compiles and runs
on. It is **not** the environment × backend implementation matrix, and the two
must not be conflated.

The env×backend wiring status is owned solely by the Coordinator
(`include/zcsr/linear_space/coordinator.h`, implementation in
`modules/linear_space/linear_space.c`), queried per cell through
`zcsr_linear_space_env_backend_status` / `_status_name`. Per-cell state:

- `GL` × {`2D`, `2.5D`, `3D_ORTHO`, `3D_PERSPECTIVE`} = `IMPLEMENTED`;
- `Vulkan` / `D3D12` / `Metal` × every closed environment =
  `TARGET_UNIMPLEMENTED` (reserved architecture slots only; never faked as
  wired).

A GL platform leaf absent from this section's deployment baseline does not mean
its env×backend GL cell is unimplemented; conversely, a `TARGET_UNIMPLEMENTED`
reserved backend has no platform leaf here. `zcsr_linear_space_select` writes
its selection only when that cell is `IMPLEMENTED`; otherwise it returns false
and leaves `*out` untouched.

### 10.1 Written deployment targets and baseline

These are the written deployment targets. They are deployment baselines, not a
claim that older versions cannot work.

| Platform | Deployment baseline | Build declaration |
|---|---|---|
| Android | Android 13+ (API 33+) | `minSdkVersion=33`; Manifest `<uses-feature android:glEsVersion="0x00030000" android:required="true" />` |
| Windows | Windows 10+ | |
| Linux / SteamOS | Linux 2026 / SteamOS current PC version baseline | no hard-coded kernel-version check; this user-space and driver baseline is the deployment reference |
| macOS | macOS 15+ | `CMAKE_OSX_DEPLOYMENT_TARGET=15.0` |

Older versions are not supported. They may work incidentally, but no
compatibility shims are promised. No APIs are removed from target
devices: capability fallbacks that target devices still need — for
example EGL 1.4 with `EGL_KHR_create_context`, or EGL < 1.5 without
`EGL_KHR_get_all_proc_addresses` resolving core entries from the matching
client library — remain supported capability paths and are not an OS-version
compatibility promise. Android's API level is independent of the runtime GLES
version and capability checks: API 33+ is the baseline, never a substitute for
the runtime checks.

### 10.2 Deployment matrix

| Platform | Window/context API | Required API family and floor | Context request | Persistent ring | Notes |
|---|---|---|---|---|---|
| Android | EGL + OpenGL ES | GLES >= 3.0 | ES 3.x context; `eglBindAPI(EGL_OPENGL_ES_API)` | ES 3.1+ **and** current-context `GL_EXT_buffer_storage` **and** resolved `glBufferStorageEXT` **and** all other §8.1 conditions; ES 3.0 / missing extension / missing entry = `GL_DYNAMIC_DRAW` only | EGL is the window-system API here; the client API is GLES. `EGL_OPENGL_ES3_BIT_KHR` fallback handles compilation only and never replaces runtime capability checks. RGBA16F color-renderability must be confirmed by current-context extension information plus a real FBO completeness probe; unavailable = explicit creation failure, never a silent RGBA8 fallback; ES 3.2 core or ES 3.0/3.1 extensions may satisfy it. |
| Windows | WGL + Desktop OpenGL | Desktop OpenGL 3.3 Core; must be a vendor ICD; Microsoft's OpenGL 1.1 generic implementation is not a satisfying context | 3.3 Core profile through `WGL_ARB_create_context` and `WGL_ARB_create_context_profile` | Desktop rule: GL 4.4+ core or `GL_ARB_buffer_storage` advertised, plus §8.1 conditions 2–8; core 4.4 does not require the ARB string | Traditional `PFD` + `ChoosePixelFormat` + `SetPixelFormat` is retained; `WGL_ARB_pixel_format` is not required. Never re-choose or replace the pixel format on the same window DC after `SetPixelFormat`; a separate advanced PFD requires a separate bootstrap window. |
| Linux X11 | GLX + Desktop OpenGL | Desktop OpenGL 3.3 Core | 3.3 Core profile with `shareList = NULL`; `glXQueryVersion >= 1.3` and `GLX_ARB_create_context` plus `GLX_ARB_create_context_profile` checked | Desktop rule | Failure path reclaims context, child window, drawable and display correctly; GLES shaders and the GLES loader are never used. |
| Linux Wayland | EGL + Desktop OpenGL | Desktop OpenGL 3.3 Core | `eglBindAPI(EGL_OPENGL_API)`, `EGL_RENDERABLE_TYPE` includes `EGL_OPENGL_BIT`, 3.3 Core profile through EGL 1.5 or `EGL_KHR_create_context`, `EGL_NO_CONTEXT` | Desktop rule | EGL is not GLES: this leaf creates Desktop OpenGL contexts and must never be classified as GLES because EGL is used. |
| macOS | Cocoa/NSOpenGL + Desktop OpenGL | Desktop OpenGL 4.1 Core (`NSOpenGLProfileVersion4_1Core`); uses only the shared GL 3.3 / GLSL 3.30 subset | 4.1 Core profile | Vetoed by §8.1 condition 9; `GL_DYNAMIC_DRAW` only | No 3.3 Core profile option is assumed; no Legacy profile may substitute; `GL_ARB_buffer_storage` is not chased even if the driver advertises it. |

Desktop persistent-ring general rule: desktop GL 4.4+ core **or**
`GL_ARB_buffer_storage` advertised, plus §8.1 conditions 2–8. Core 4.4 does not
require the ARB string. Android follows the GLES rows in §8.1 and §10.2.

Float attachments: on GLES 3.0 the renderability of floating-point colour
attachments depends explicitly on `GL_EXT_color_buffer_float` or
`GL_EXT_color_buffer_half_float` (the half-float variant). The colour pipeline
admission requires current-context extension information plus a real FBO
completeness probe, so the format matrix is decided by the probe, not by the
version string. A context that fails the probe does not create a renderer; it
never silently falls back to RGBA8 or to a different colour pipeline.

### 10.3 Platform creation and post-creation checks

Every platform leaf follows the same order: create the final context, make it
current, load the GLAD base entries, run the internal actual-context validation
of §2.1, and only then probe GPU capabilities and initialize modules. Failure at
any stage is classified internally (§10.4), reclaims all platform resources and
leaves no current context behind.

- **Android EGL (`glrender_platform_egl.c`).**
  - `eglBindAPI(EGL_OPENGL_ES_API)` before context creation. EGL 1.5 provides
    core context creation; on EGL 1.4 the leaf must verify the
    `EGL_KHR_create_context` extension before relying on that path.
  - `EGLConfig` is chosen with `EGL_RENDERABLE_TYPE` requesting an ES3
    Renderable (and the chosen config is confirmed). The
    `EGL_OPENGL_ES3_BIT_KHR` header fallback exists only so compilation works on
    headers that lack the macro; it is never a runtime capability check.
  - After `eglMakeCurrent`, query the current Context with
    `eglQueryContext(display, context, EGL_CONTEXT_CLIENT_TYPE)` and
    `EGL_CONTEXT_CLIENT_VERSION`: the client type must be
    `EGL_OPENGL_ES_API` and the client version >= 3. `eglQueryString(EGL_CLIENT_APIS)`
    must not be used as a substitute for querying the current Context's API.
  - Actual-context validation expects GLES, requires actual GLES >= 3.0 and
    GLSL ES >= 3.00, and never queries Desktop profile state. The Android
    render path targets an ES 3.2 context; the ES 3.0 level is the declared
    minimum floor.
  - RGBA16F color-renderability is decided by current-context extension
    information plus real FBO completeness; failure fails creation explicitly
    and never falls back to RGBA8. Android EGL error classification is kept
    separate from Desktop GL classification.
- **Windows WGL (`glrender_platform_wgl.c`).**
  - After the bootstrap context is current, check
    `WGL_ARB_create_context` and `WGL_ARB_create_context_profile`; missing
    extensions are create-context extension failures.
  - Retain the traditional `PFD` + `ChoosePixelFormat` + `SetPixelFormat` path.
    Check the final pixel format has `PFD_DRAW_TO_WINDOW`, `PFD_SUPPORT_OPENGL`,
    RGBA colour bits and double buffering as required. Do not require
    `WGL_ARB_pixel_format`. Never select or replace a pixel format on the same
    window DC after `SetPixelFormat` has succeeded; a separate advanced PFD needs
    a separate bootstrap window.
  - Microsoft's OpenGL 1.1 generic implementation is rejected: a vendor ICD is
    required. After the final context is current, actual-context validation
    requires Desktop GL >= 3.3, `GL_CONTEXT_CORE_PROFILE_BIT` without
    `GL_CONTEXT_COMPATIBILITY_PROFILE_BIT`, and GLSL >= 3.30.
- **Linux X11 GLX (`glrender_platform_glx.c`).**
  - Check `glXQueryVersion >= 1.3`, `GLX_ARB_create_context` and
    `GLX_ARB_create_context_profile`. Request a 3.3 Core context with
    `shareList = NULL`; select the child window's FBConfig/visual and verify the
    chosen FBConfig.
  - After the final context is current, load GLAD base entries and run
    actual-context validation: Desktop family, version >= 3.3, Core profile and
    GLSL >= 3.30. On failure, reclaim the context, child window, drawable and
    display correctly. Never use GLES shaders or a GLES loader on this leaf.
- **Linux Wayland EGL (`glrender_platform_egl_wayland.c`).**
  - `eglBindAPI(EGL_OPENGL_API)`; the config requires `EGL_OPENGL_BIT`; request
    a 3.3 Core context with `EGL_NO_CONTEXT`. Verify EGL 1.5 or
    `EGL_KHR_create_context`. The resolver is the single `eglGetProcAddress`
    entry with a Desktop GL client-library fallback when EGL < 1.5 without
    `EGL_KHR_get_all_proc_addresses`; never fall back to a GLES library.
  - After current, query the current Context's `EGL_CONTEXT_CLIENT_TYPE` and
    client major/minor where EGL exposes them (`eglQueryContext`; not
    `eglQueryString(EGL_CLIENT_APIS)` as a substitute), and run actual-context
    validation for Desktop family, actual version, Core profile and GLSL >= 3.30.
  - Manage display, `wl_egl_window`, native Wayland surface and context lifetimes correctly,
    including cleanup on every failure path. CMake must probe and link
    `wayland-egl`, `EGL`, `OpenGL` and `dl`, and configure must fail explicitly
    when a required dependency is missing. EGL presence never classifies the
    context as GLES.
- **macOS Cocoa/NSOpenGL (`glrender_cocoa.m`).**
  - The pixel format requests `NSOpenGLProfileVersion4_1Core`; 3.3 Core is not
    assumed to have a profile option and a Legacy profile is never a substitute.
    The shared GLSL 3.30 shader source is used.
  - Actual-context validation requires Desktop family, OpenGL >= 4.1, Core
    profile and GLSL >= 3.30. Persistent ring is vetoed by §8.1 condition 9.
  - `gladLoadGLLoader` and every failure path clear the current context and
    release the context, view and pixel format. `CMAKE_OSX_DEPLOYMENT_TARGET`
    is `15.0`.

### 10.4 Internal failure classification and resource reclamation

Failure classification is internal and adds no public API. Classes must cover at
least: display/window initialization; pixel format or FBConfig selection;
bootstrap context; create-context extension missing; requested version or
profile refused; make-current; GLAD base-entry loading; actual-context
validation; and renderer core module initialization.

Every failure log carries the backend name, requested API family, requested
version and profile, stage, and error reason. The fixed desktop-only message
that claims a GL 3.3 core context is missing must not be used as a generic
platform-init failure text.

Platform resource discipline:

- A failed `platform_init` reclaims every platform resource it created and
  leaves no current context behind.
- `platform_destroy` supports partially initialized state and is idempotent: it
  is safe after any partial `platform_init` failure and on repeated calls.
- Module destroy paths are not called from a failed creation; the unshared
  context is reclaimed through `platform_destroy` (§8.8).
- Android EGL error classification is kept separate from Desktop GL error
  classification; the two must not be mixed.

### 10.5 Default framebuffer depth attachment

Conclusion: the default window framebuffer is used only for the final
full-screen composite/present (`frame_encode` disables depth test, blending and
scissor). The 3D main pass renders to `frame_fbo`, which carries a depth
attachment; shadow passes use a dedicated depth FBO; 2D and lighting passes use
their own FBOs. Therefore depth and stencil size 0 in the WGL PFD, the Android
`EGLConfig` and the macOS `NSOpenGLPixelFormat` are intentional and remain.

Constraint: any pass that performs depth or stencil testing directly on
the default framebuffer must simultaneously modify the corresponding platform
pixel format / `EGLConfig` / `NSOpenGLPixelFormat` and verify the actual selected
configuration. No pass may silently rely on a default depth or stencil buffer
that was never requested.

## 11. Acceptance criteria

No public renderer fault switch is added and no global GL function table is
built. Each row states the required result under its scenario; a row applies
to a platform only when that platform builds the corresponding leaf.

| # | Scenario | Required result | Rule |
|---|---|---|---|
| 1 | `ZCSR_INST_PERSISTENT_SLOTS = 3`, high GPU load, repeated mid-frame wrap | no tearing, no overwrite, no unexplained batch loss | §8.3, §8.7 |
| 2 | upload → same-frame diagnostic → same-frame upload | the write waits on the diagnostic fence; reads are aggregated behind one fence; a timeout retains the fence and a retry waits on it again | §8.4, §8.5 |
| 3 | diagnostic entered from a non-zero slot | cursor unchanged — `inst_slot`, `inst_frame_off`, `inst_wraps` identical before and after; slot 0 reads fenced before the next write to slot 0 | §8.3, §8.5 |
| 4 | upload toggled off and on with no diagnostic draw, on a persistent and on a degraded backend | no diagnostic state is produced or consumed; on a degraded backend the toggle is inert and the upload proceeds | §8.5, §10 |
| 5 | same-frame wrap | `leave` before switch, `enter` before write, in that order | §8.3, §8.7 |
| 6 | mapped write at the end of a slot | `need > slot_cap - frame_off` wraps first; nothing crosses `slot_cap` | §8.7 |
| 7 | wrap needed more than `slot_count - 1` times in one frame | batch refused; the normal ring upload path does not write the same slot twice in one frame | §8.3, §8.7 |
| 8 | batch larger than `slot_cap` | refused before any copy; staging array not overrun | §8.7 |
| 9 | count is 0 while the cursor sits in the last slot with `inst_frame_off == slot_cap` | returns success with no upload address computed, no fence wait, no memcpy, no draw, no counter change | §8.7 |
| 10 | batch refused mid-frame | no `submitted`, no `done`, no `frame_off`, no `upload_bytes` change | §8.7 |
| 11 | diagnostic batch draws while skipping the upload | `stat_inst_upload_bytes` unchanged | §8.5, §8.7 |
| 12 | `glFenceSync` returns NULL, including while a diagnostic read has not yet been fenced | no write; renderer latch set; no retry loop; the slot awaiting a fence is not overwritten; owner recreates | §8.3, §8.6 |
| 13 | `glClientWaitSync` returns `GL_TIMEOUT_EXPIRED` | fence kept, offset not committed, no write, retried next frame | §8.4 |
| 14 | `glClientWaitSync` returns `GL_WAIT_FAILED` | no write; fence kept; renderer failed and not resurrected | §8.4, §8.6 |
| 15 | after a latch, a batch targets another slot or the plain `GL_DYNAMIC_DRAW` path | the latch refuses both; the plain path returns 0 with no write | §8.3, §8.6 |
| 16 | `glClientWaitSync` returns a status other than ALREADY_SIGNALED / CONDITION_SATISFIED / TIMEOUT_EXPIRED / WAIT_FAILED | renderer latched and the status logged | §8.4, §8.6 |
| 17 | frame boundary: leaving the slot | holds a live fence before the switch | §8.3 |
| 18 | after the slot switch | `inst_frame_off` and `inst_wraps` are zero | §8.3 |
| 19 | failed leave at the boundary | cursor untouched; latch set | §8.3, §8.6 |
| 20 | latched renderer reaches the boundary | no GL call; cursor untouched | §8.3, §8.6 |
| 21 | diagnostic read spans a frame boundary | the flag survives the boundary; the read is covered by a fence before any later write to slot 0, or by the teardown barrier (§8.8) if no such write occurs and the renderer is not latched | §8.5, §8.8 |
| 22 | diagnostic draw while slot 0 is Active in the same frame (`inst_diag_drew`) | no cursor change; diagnostic reads consume no wrap budget; every slot-0 write is blocked until a post-read fence is recorded and satisfied | §8.4, §8.5 |
| 23 | stride outside `1..ZCSR_GL_MAX_INSTANCE_STRIDE` | latched and logged as a broken invariant; not reported as a refused batch | §8.7 |
| 24 | `inst_frame_off > slot_cap` | latched and logged as a broken invariant | §8.7 |
| 25 | invalid cursor state (`slot_count == 0`, `inst_slot >= slot_count`, `inst_wraps >= slot_count`, persistent ring `slot_count != ZCSR_INST_PERSISTENT_SLOTS`) | latched and logged as a broken invariant | §8.3 |
| 26 | `enter` / `leave` slot argument outside the current slot count | latched and logged as a broken invariant | §8.3 |
| 27 | `inst_slot_enter` receives an in-range slot that is not the current `inst_slot` | sets `render_failed`; no write is performed | §8.4 |
| 28 | plain `GL_DYNAMIC_DRAW` submit with an invalid current slot / latched renderer | fails before the offset is computed; no write | §8.3, §8.7 |
| 29 | COMPACT build without `glVertexAttribIPointer` | initialisation fails; other layouts unaffected | §3, §8.1 |
| 30 | Windows 10+ WGL desktop 3.3 without the ARB extension | Windows deployment baseline is Windows 10+. Check `WGL_ARB_create_context` and `WGL_ARB_create_context_profile`; retain traditional PFD + `ChoosePixelFormat` + `SetPixelFormat`; verify final PFD has `PFD_DRAW_TO_WINDOW`, `PFD_SUPPORT_OPENGL`, RGBA colour bits and double buffering; `WGL_ARB_pixel_format` is not required; never re-choose or replace the pixel format on the same window DC after `SetPixelFormat`; reject the Microsoft OpenGL 1.1 generic implementation. After the final context is current and GLAD base entries load, and before capability probing or module init, actual-context validation proves Desktop family, `GL_MAJOR_VERSION`/`GL_MINOR_VERSION` >= 3.3, Core profile set without compatibility, GLSL >= 3.30; a wrong-family context is rejected; a failed parse never guesses the family from a compile macro; `cap_core_33` agrees with validation and gates creation; real shader compile/link remains the final proof. Persistent ring is not admitted and falls back to `GL_DYNAMIC_DRAW`. Default framebuffer depth check: the default window framebuffer is used only for final full-screen composite/present (`frame_encode` disables depth test, blend and scissor); the 3D main pass uses `frame_fbo` with a depth attachment, shadows use a dedicated depth FBO, and 2D/lighting use their own FBOs; depth/stencil 0 in PFD/`EGLConfig`/`NSOpenGLPixelFormat` is intentional; any pass doing depth/stencil on the default framebuffer must update the platform pixel format/`EGLConfig`/`NSOpenGLPixelFormat` and verify the actual config, never silently relying on an absent default depth buffer | §8.1, §10.1, §10.2, §10.3, §10.5 |
| 31 | Linux X11 GLX desktop 3.3 with the ARB extension (Linux 2026 / SteamOS current PC baseline; no hard-coded kernel-version check) | Check `glXQueryVersion >= 1.3`, `GLX_ARB_create_context` and `GLX_ARB_create_context_profile`; request 3.3 Core with `shareList = NULL`; select and verify the child window's FBConfig/visual; after current + GLAD load actual-context validation proves Desktop family, version >= 3.3, Core profile and GLSL >= 3.30; persistent ring admitted with §8.1 entries; failure path correctly reclaims context, child window, drawable and display; GLES shaders/loader are never used | §8.1, §10.1, §10.2, §10.3 |
| 32 | Linux Wayland EGL desktop 4.4 core, ARB string absent (Linux 2026 / SteamOS current PC baseline) | `eglBindAPI(EGL_OPENGL_API)`; config requires `EGL_OPENGL_BIT`; request 3.3 Core with `EGL_NO_CONTEXT`; verify EGL 1.5 or `EGL_KHR_create_context`; resolver is the single `eglGetProcAddress` with Desktop GL client-library fallback on EGL < 1.5 without all-addresses (never GLES); after current, `eglQueryContext` checks `EGL_CONTEXT_CLIENT_TYPE` and client major/minor where exposed (not `eglQueryString(EGL_CLIENT_APIS)` as substitute); GL validation verifies actual version/profile/GLSL >= 3.30; CMake probes and links `wayland-egl`/`EGL`/`OpenGL`/`dl` and fails explicitly when missing; display/`wl_egl_window`/native Wayland surface/context lifecycle and failure cleanup are correct; EGL is never classified as GLES; persistent ring admitted (core 4.4, ARB string not required) | §8.1, §10.1, §10.2, §10.3 |
| 33 | macOS 15+ Cocoa 4.1 Core | macOS baseline is macOS 15+ with `CMAKE_OSX_DEPLOYMENT_TARGET=15.0`; pixel format requests `NSOpenGLProfileVersion4_1Core`; no 3.3 Core profile option is assumed and Legacy profile never substitutes; shared GLSL 3.30 shaders are used; actual-context validation proves Desktop family, OpenGL >= 4.1, Core profile and GLSL >= 3.30; persistent ring vetoed by §8.1 condition 9 and uses `GL_DYNAMIC_DRAW`; `gladLoadGLLoader` and every failure path clear the current context and release context/view/pixel format | §8.1, §10.1, §10.2, §10.3 |
| 34 | Android 13+ (API 33+), ES 3.2 context, ES 3.0 floor | Build declaration `minSdkVersion=33` and Manifest `<uses-feature android:glEsVersion="0x00030000" android:required="true" />`; `eglBindAPI(EGL_OPENGL_ES_API)`; `EGLConfig` confirms `EGL_RENDERABLE_TYPE` ES3 Renderable; EGL 1.5 core context creation or EGL 1.4 with verified `EGL_KHR_create_context`; `EGL_OPENGL_ES3_BIT_KHR` header fallback is compile-only; after current, `eglQueryContext` reports `EGL_CONTEXT_CLIENT_TYPE = EGL_OPENGL_ES_API` and client version >= 3 (not `eglQueryString(EGL_CLIENT_APIS)`); actual-context validation after GLAD load proves GLES family, `GL_MAJOR_VERSION`/`GL_MINOR_VERSION` >= 3.0 floor, GLSL ES >= 3.00, never queries Desktop profile state, rejects wrong family, `cap_gles3` agrees and gates creation, shader compile/link remains final proof; the Android render path targets an ES 3.2 context; persistent ring not admitted and uses `GL_DYNAMIC_DRAW`; Android EGL error classification is not mixed with Desktop GL | §2.1, §10.1, §10.2, §10.3, §10.4 |
| 35 | Android GLES 3.1+ with `EXT_buffer_storage` | `glBufferStorageEXT` and `_EXT` storage/persistent/coherent flags used; admitted only with ES >= 3.1 + current-context `GL_EXT_buffer_storage` advertised + `glBufferStorageEXT` resolved + all other §8.1 conditions | §10, §8.1, §8.1.1 |
| 36 | capability admitted, but a required entry point (conditions 2–7) did not resolve | record the missing entries and degrade to the `GL_DYNAMIC_DRAW` ring; not reported as "unsupported" | §8.1 |
| 37 | Android without float colour buffer support | RGBA16F color-renderability is confirmed by current-context extension information plus a real FBO completeness probe; ES 3.2 core or ES 3.0/3.1 extensions may satisfy it; renderer creation fails explicitly on failure and never silently falls back to RGBA8 | §10, §8.1 |
| 38 | EGL 1.4 without the all-addresses extension (Android EGL and Wayland EGL) | verify `EGL_KHR_create_context` on EGL 1.4; Android core GLES entry points resolve from the GLES client library; Wayland core Desktop GL entry points resolve from the Desktop GL client library, never from a GLES library | §6, §10.3 |
| 39 | `glBufferStorage` raises `GL_OUT_OF_MEMORY` | renderer creation fails; no fallback allocation in the same context | §8.1 |
| 40 | `glMapBufferRange` returns NULL and raises `GL_OUT_OF_MEMORY` | renderer creation fails | §8.1 |
| 41 | storage raises `GL_INVALID_OPERATION` (wrong flags or ABI) | creation fails and logs the code; not reported as "unsupported" | §8.1 |
| 42 | a stale GL error remains before the probe | every code is logged and drained first; none is attributed to `glBufferStorage`; a stale `GL_OUT_OF_MEMORY` fails renderer creation before the storage call | §8.1 |
| 43 | `glBufferStorage` raises `GL_OUT_OF_MEMORY` during persistent-ring setup | the drain stops at the first `GL_OUT_OF_MEMORY`; after logging, no further GL call and no module GL-object destroy path; the unshared context is destroyed via `zcsr_gl_platform_destroy` and creation returns NULL; no fallback allocation | §8.1, §8.8 |
| 44 | `glMapBufferRange` returns NULL and raises `GL_OUT_OF_MEMORY` | the drain stops at the first `GL_OUT_OF_MEMORY`; after logging, no further GL call and no module GL-object destroy path; the unshared context is destroyed via `zcsr_gl_platform_destroy` and creation returns NULL; no fallback allocation | §8.1, §8.8 |
| 45 | a stale error remains before the ring probe (pre-drain) | a non-terminal stale code is logged and cleared and is not attributed to any ring call; a stale `GL_OUT_OF_MEMORY`, `GL_CONTEXT_LOST` (0x0507) or drain exhaustion fails creation before any ring GL call; after a terminal code no further GL call | §8.1 |
| 46 | program A → B → A | engine uniforms re-uploaded on each switch | §9 |
| 47 | program unchanged, drawable resized | viewport and `u_view` updated; sampler uniforms not re-sent | §9 |
| 48 | external pass changes program and viewport | cache rebuilt on return | §9 |
| 49 | cached program, texture or VAO deleted and its GL name reused; viewport origin moves without size change | the corresponding cache domains are invalidated; engine state is explicitly rebound on next use | §9 |
| 50 | cached texture binding does not imply its unit is active | every texture-cache helper establishes `glActiveTexture(GL_TEXTURE0)` / `GL_TEXTURE0+1` before the cached binding check and before any cache-hit early return; any later reliance on a unit establishes it explicitly | §9 |
| 51 | create, destroy, create | backend slots re-resolved in the new context; optional capability probe state (including clip control) belongs to the current renderer/context lifecycle and is re-resolved and re-probed on each creation, with no process-lifetime slot or permanent probed flag; `glUniformMatrix4fv` is resolved once at module init or taken from the GLAD core entry and is never resolved per draw; `glGetStringi` uses the unified source (GLAD core entry or one per-context single local slot), with no macOS special independent underlying entry source | §7.1, §7.2, §2.1 |
| 52 | destroy while the current slot has no fence | GPU synchronised (teardown barrier) before unmap | §8.8 |
| 53 | `make_current` fails, then destroy; also partial `platform_init` failure and repeated `platform_destroy` | no GL calls; platform context still torn down; internal failure classes cover display/window initialization, pixel format/FBConfig, bootstrap context, create-context extension missing, requested version/profile refused, make-current, GLAD base-entry load, actual-context validation and renderer core module init; logs carry backend, requested API, version, Profile, stage and error reason, with no fixed desktop-only GL 3.3 core message; failed `platform_init` reclaims all platform resources; `platform_destroy` supports partial initialization, is idempotent and leaves no current context; Android EGL error classification is never mixed with Desktop GL | §8.8, §10.3, §10.4 |
| 54 | destroy after `render_failed` | no GL cleanup relied upon; the renderer-owned unshared context is torn down and its objects are reclaimed | §8.8 |
| 55 | new renderer instance after prior teardown (fresh or released caller-owned storage) | `render_failed` false; all fences NULL; diagnostic flag false; all six cache-valid bits false; cursor and offsets zero before any ring or cache operation | §7.3, §8.2, §9 |
| 56 | latched renderer / unlatched renderer / NULL renderer | `zcsr_gl_renderer_failed` returns true / false / false | §8.6, header |
| 57 | 32-bit and Win64 builds | every §5 signature and calling-convention macro match the platform: `GLintptr` / `GLsizeiptr` widths correct on 32-bit; Win32 x86 `__stdcall`; Win64 unified x64 calling convention | §5 |
| 58 | renderer fields added | `_Static_assert` and `zcsr_gl_renderer_bytes_required()` agree | §7.3 |
| 59 | `GL_CONTEXT_LOST` (0x0507) returned by any creation drain, or a drain exhausted after 16 codes; also a teardown preflight drain or a drain after `glFinish` that detects any GL error | creation: the drain stops immediately or is exhausted; the context is unusable and creation fails with no further GL call, no module GL destroy, and the unshared context destroyed via the platform leaf, returning NULL; recognized by value even when headers define neither macro. Teardown: any error in the preflight skips all remaining GL cleanup; after persistent `glFinish`, an error skips fence deletion, unmap and module GL destroy; `platform_destroy` still runs | §8.1, §8.8 |
| 60 | two same-frame plain uploads exceeding one slot, plus a batch larger than `ZCSR_GL_MAX_INSTANCES` | chunks split to at most `ZCSR_GL_MAX_INSTANCES`; each slot is `ZCSR_GL_MAX_INSTANCES * sizeof(zcsr_gl_instance_plain)` across 8 slots; `plain_slot` / `plain_frame_off` rotate and reset on wrap with one logged warning; no per-slot fence, no `glClientWaitSync`, no GPU wait; no no-tearing or no-overwrite guarantee; `inst_diag_drew` neither set nor consumed | §8.7 |
| 61 | `zcsr_gl_set_instance_orphan(r, enabled)` on a degraded `GL_DYNAMIC_DRAW` ring and on a persistent ring | degraded: each upload issues `glBufferData(..., NULL, GL_STREAM_DRAW)` over all slots, discarding prior contents; persistent: toggle has no effect, immutable storage is never reallocated; not combined with §8.5 diagnostic readback | §8.7, §8.5 |

## 12. Invariants

1. Memory the GPU may still read is never written by the CPU.
2. `fence == NULL` never implies "unused"; only `inst_frame_off` bounds the region
   that may be appended to.
3. No write crosses `slot_cap`, and none exceeds the active slot's remaining
   space, whatever the free space elsewhere in the ring.
4. No write overwrites a slot a diagnostic read is still reading: every
   diagnostic read is covered by a fence recorded before the next write to
   slot 0, and that write waits for the fence. This invariant belongs to the
   persistent instanced ring; the plain `GL_DYNAMIC_DRAW` ring gives no
   overwrite-safety guarantee (§8.7).
5. No synchronisation failure is ever interpreted as "slot free". It is terminal
   for the renderer, and the latch is never cleared in place.
6. A batch that was not submitted neither increments a counter nor consumes ring
   capacity.
7. Each counter increments on the path of the operation it counts.
8. Three verdicts — "the driver cannot do this", "this attempt failed", and
   "this invariant is broken" — are never collapsed into one: the first degrades,
   the second latches, and the third latches and is logged as well.
   `GL_TIMEOUT_EXPIRED` and a refused batch are transient per-batch refusals, not
   verdicts and not a latch. Renderer-creation failures are separate and
   governed by section 8.1.
9. A function pointer or mapping from a destroyed context is never reused.
   Optional capability probe state, including clip control, belongs to the
   current renderer/context lifecycle and is re-resolved and re-probed on each
   creation; no process-lifetime optional-feature cache exists.
10. The frozen floor never grows; optional capabilities never raise it. A
   context reaches capability probing or module initialization only after
   actual-context validation (§2.1) proves the expected API family, the
   platform's minimum actual version, the Desktop Core profile where applicable
   and the GLSL floor, with capability flags agreeing with that verdict.
11. A freshly created renderer starts clean and is never re-initialized in
    place: `render_failed`, `inst_persist_ready`, `inst_skip_upload` and
    `inst_diag_drew` are false; `inst_persist_map` and every
    `inst_slot_fence[]` entry are NULL; `inst_vbo`, `inst_slot`,
    `inst_frame_off` and `inst_wraps` are zero; and all six cache validity bits
    are false. Reuse requires destroy and a fresh create (§7.3, §8.2, §9).

## 13. Non-goals

- No compute shaders, SSBOs, image load/store, direct state access or SPIR-V.
  The first three need a second shading-language version; the fourth changes the
  state-addressing model; the fifth drops macOS.
- No global entry-point table. The platform resolves names; each module owns the
  slots it consumes.
- No second renderer, no shared GL context and no share group. A renderer owns
  its context exclusively and shares it with nobody; any share-group
  reclamation would pass to the share-group owner (section 8.8).
- No render-pass abstraction and no change to the downstream state contract.
- No per-slot fence or overwrite-safety guarantee for the plain `GL_DYNAMIC_DRAW`
  ring. The plain tier remains supported; its slot layout and rotation are
  bounded as in section 8.7, but it has no GPU wait and may overwrite a slot
  still being read.
- No `glFinish` in any path other than the teardown barrier of §8.8, and there
  only on the persistent ring during normal unlatched teardown.
- No in-place resynchronisation after a sync failure, and no robustness-based
  recovery. `GL_KHR_robustness` / `GL_ARB_robustness` are not required, so context
  loss cannot be detected reliably; a sync failure latches `render_failed` and the
  renderer is recreated. This is why §8.6 has no `glFinish` branch: the drain
  could not attest to anything without robustness queries to back it up. The
  numeric `0x0507` check is opportunistic recognition inside creation-phase
  error drains only; it is not a recovery or detection guarantee.
- No compatibility shims for OS versions older
  than the §10.1 deployment baselines. Older versions may work incidentally
  only; the capability fallbacks retained for target devices are not
  an OS-version compatibility promise.
