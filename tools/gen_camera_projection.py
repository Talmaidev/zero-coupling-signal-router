#!/usr/bin/env python3
"""Single-source projection generator for the strong-typed 2D / 2.5D cameras.

Each camera identity has its own independent projection source file under
``projection/`` (``camera_2d.proj.json``, ``camera_2_5d.proj.json``). The
generator renders, per camera, two checked-in artifacts:

  * a CPU forward-projection inline header, consumed by the matching
    ``modules/camera_*`` translation unit;
  * a GLSL vertex projection fragment header, consumed by every geo VS
    variant (flat / textured / normal-mapped) in ``modules/glrender``.

The two cameras are independent sources: there is no shared base struct, no
shared parameter block, and no merged ``u_k`` branch. The generator only
re-renders the algebraic lines declared in each source; it never synthesizes a
second formula. The inverse mapping stays hand-written in the camera module
and is not generated here.

Usage:
    python gen_camera_projection.py <source_dir> <out_dir>

``<source_dir>`` holds the ``*.proj.json`` sources; ``<out_dir>`` receives the
generated ``*.h`` headers. The generator depends only on the Python standard
library.
"""

import json
import os
import re
import sys

SCHEMA = "zcsr.projection.v1"

# World argument -> GLSL attribute component.
GLSL_WORLD = {
    "wx": "a_pos.x",
    "wy": "a_pos.y",
    "wz": "a_pos.z",
}

TOKEN_RE = re.compile(r"[A-Za-z_][A-Za-z0-9_]*|[0-9]+(?:\.[0-9]+)?")
NUM_RE = re.compile(r"^[0-9]+(?:\.[0-9]+)?$")

# Camera identity -> (source stem, CPU function name, forward guard macro,
# GLSL fragment macro). The two entries never share a generated symbol.
CAMERAS = {
    "camera_2d": {
        "stem": "camera_2d",
        "fn": "zcsr_generated_camera_2d_forward",
        "cpu_guard": "ZCSR_GENERATED_CAMERA_2D_FORWARD_H",
        "glsl_macro": "ZCSR_GLSL_CAMERA_2D_PROJECTION",
    },
    "camera_2_5d": {
        "stem": "camera_2_5d",
        "fn": "zcsr_generated_camera_2_5d_forward",
        "cpu_guard": "ZCSR_GENERATED_CAMERA_2_5D_FORWARD_H",
        "glsl_macro": "ZCSR_GLSL_CAMERA_2_5D_PROJECTION",
    },
}


class SourceError(ValueError):
    """Raised when a projection source fails schema validation."""


def _transform_rhs(rhs, cpu_table, world_args, intermediates, side):
    """Rewrite one RHS expression for the CPU or GLSL side.

    ``cpu_table`` maps a source uniform name to
    ``{"cpu": <C expression>, "glsl": <GLSL expression>}``.
    """
    out = []
    pos = 0
    for match in TOKEN_RE.finditer(rhs):
        out.append(rhs[pos:match.start()])
        tok = match.group(0)
        if tok in cpu_table:
            out.append(cpu_table[tok][side])
        elif tok in world_args:
            out.append(GLSL_WORLD[tok] if side == "glsl" else tok)
        elif tok in intermediates:
            out.append(tok)
        elif NUM_RE.match(tok):
            if side == "cpu" and "." not in tok:
                out.append(tok + ".0f")
            elif side == "cpu":
                out.append(tok + "f")
            else:
                out.append(tok)
        else:
            raise SourceError(
                "unknown identifier '%s' in expression '%s'" % (tok, rhs)
            )
        pos = match.end()
    out.append(rhs[pos:])
    return "".join(out)


def load_source(path):
    with open(path, "r", encoding="utf-8") as fh:
        src = json.load(fh)

    if src.get("schema") != SCHEMA:
        raise SourceError("%s: schema must be %s" % (path, SCHEMA))
    camera_id = src.get("id")
    if camera_id not in CAMERAS:
        raise SourceError("%s: unknown camera id '%s'" % (path, camera_id))

    uniforms = src.get("uniforms")
    if not isinstance(uniforms, list) or not uniforms:
        raise SourceError("%s: uniforms must be a non-empty list" % path)

    cpu_table = {}
    for uni in uniforms:
        name = uni.get("name")
        cpu_field = uni.get("cpu_field")
        glsl = uni.get("glsl")
        if not name or not cpu_field or not glsl:
            raise SourceError("%s: uniform entry missing fields" % path)
        cpu_expr = "c->" + cpu_field
        if uni.get("cpu_as") == "float":
            cpu_expr = "(float)" + cpu_expr
        cpu_table[name] = {"cpu": cpu_expr, "glsl": glsl}

    forward = src.get("forward")
    if not isinstance(forward, list) or len(forward) != 4:
        raise SourceError("%s: forward must be a 4-line list" % path)
    lhs = [entry[0] for entry in forward]
    if lhs != ["u", "v", "sx", "sy"]:
        raise SourceError(
            "%s: forward lhs must be u, v, sx, sy (got %s)" % (path, lhs)
        )

    world_args = src.get("world_args")
    if not isinstance(world_args, list) or not world_args:
        raise SourceError("%s: world_args must be a non-empty list" % path)
    for arg in world_args:
        if arg not in GLSL_WORLD:
            raise SourceError("%s: unknown world arg '%s'" % (path, arg))

    intermediates = {"u", "v"}
    cpu_lines = []
    glsl_lines = []
    for var, rhs in forward:
        cpu_lines.append(
            "    float %s = %s;"
            % (var, _transform_rhs(rhs, cpu_table, world_args, intermediates, "cpu"))
        )
        glsl_lines.append(
            "  float %s = %s;"
            % (var, _transform_rhs(rhs, cpu_table, world_args, intermediates, "glsl"))
        )

    return {
        "path": path,
        "id": camera_id,
        "struct_type": src["struct_type"],
        "title": src.get("title", camera_id),
        "world_args": world_args,
        "cpu_table": cpu_table,
        "forward": forward,
        "cpu_lines": cpu_lines,
        "glsl_lines": glsl_lines,
    }


def _cpu_arg_decls(world_args):
    return ", ".join("float " + arg for arg in world_args)


def render_cpu_header(src):
    meta = CAMERAS[src["id"]]
    stem = meta["stem"]
    guard = meta["cpu_guard"]
    fn = meta["fn"]
    struct_type = src["struct_type"]
    header_base = struct_type[5:] if struct_type.startswith("zcsr_") else struct_type

    cpu_body = "\n".join(src["cpu_lines"])
    header = """/* AUTO-GENERATED by tools/gen_camera_projection.py from projection/%(stem)s.proj.json.
 * Do not edit by hand. Regenerate through the CMake projection step or:
 *   python tools/gen_camera_projection.py <source_dir> <out_dir>
 *
 * %(title)s — forward projection only. The inverse mapping stays hand-written
 * in the camera module; this fragment is the single CPU arithmetic source for
 * this camera identity.
 */
#ifndef %(guard)s
#define %(guard)s

#include "zcsr/%(header_base)s.h"

#ifdef __cplusplus
extern "C" {
#endif

static inline void %(fn)s(
    const %(struct_type)s* c, %(args)s,
    float* out_sx, float* out_sy)
{
%(cpu_body)s
    *out_sx = sx;
    *out_sy = sy;
}

#ifdef __cplusplus
}
#endif

#endif /* %(guard)s */
""" % {
        "stem": stem,
        "title": src["title"],
        "guard": guard,
        "struct_type": struct_type,
        "header_base": header_base,
        "fn": fn,
        "args": _cpu_arg_decls(src["world_args"]),
        "cpu_body": cpu_body,
    }
    return header, stem + "_forward.h"


def render_glsl_header(src):
    meta = CAMERAS[src["id"]]
    stem = meta["stem"]
    guard = "ZCSR_GENERATED_" + stem.upper().replace("_", "_") + "_PROJECTION_H"
    macro = meta["glsl_macro"]

    # Intermediate lines u, v come straight from the source; sx/sy are grouped
    # into the screen-space vec2 p; the NDC tail is the fixed render-pipeline
    # convention shared by every variant of this camera.
    u_line, v_line, sx_rhs, sy_rhs = (
        entry[1] for entry in src["forward"]
    )
    intermediates = {"u", "v"}
    p_x = _transform_rhs(sx_rhs, src["cpu_table"], src["world_args"],
                         intermediates, "glsl")
    p_y = _transform_rhs(sy_rhs, src["cpu_table"], src["world_args"],
                         intermediates, "glsl")
    glsl_lines = [
        "  float u = " + _transform_rhs(
            u_line, src["cpu_table"], src["world_args"], intermediates, "glsl") + ";",
        "  float v = " + _transform_rhs(
            v_line, src["cpu_table"], src["world_args"], intermediates, "glsl") + ";",
        "  vec2 p = vec2(%s," % p_x,
        "                %s);" % p_y,
        "  gl_Position = vec4(p.x / u_view.x * 2.0 - 1.0,",
        "                     1.0 - p.y / u_view.y * 2.0, 0.0, 1.0);",
    ]

    quoted = "\n".join('    "%s\\n" \\' % line for line in glsl_lines)
    # Drop the trailing line continuation on the final quoted line.
    quoted = quoted[:-2]

    header = """/* AUTO-GENERATED by tools/gen_camera_projection.py from projection/%(stem)s.proj.json.
 * Do not edit by hand. Regenerate through the CMake projection step or:
 *   python tools/gen_camera_projection.py <source_dir> <out_dir>
 *
 * %(title)s — vertex projection block consumed by every geo VS variant of
 * this camera (flat / textured / normal-mapped). Each camera owns its own
 * separate fragment; do not merge two camera identities into one shader.
 */
#ifndef %(guard)s
#define %(guard)s

#define %(macro)s \\
%(quoted)s

#endif /* %(guard)s */
""" % {
        "stem": stem,
        "title": src["title"],
        "guard": guard,
        "macro": macro,
        "quoted": quoted,
    }
    return header, stem + "_projection.h"


def generate(source_dir, out_dir):
    sources = sorted(
        name for name in os.listdir(source_dir) if name.endswith(".proj.json")
    )
    if not sources:
        raise SourceError("no *.proj.json sources found in %s" % source_dir)

    seen_ids = set()
    for name in sources:
        src = load_source(os.path.join(source_dir, name))
        if src["id"] in seen_ids:
            raise SourceError("duplicate camera id '%s'" % src["id"])
        seen_ids.add(src["id"])

        cpu_header, cpu_name = render_cpu_header(src)
        glsl_header, glsl_name = render_glsl_header(src)

        os.makedirs(out_dir, exist_ok=True)
        for content, fname in ((cpu_header, cpu_name), (glsl_header, glsl_name)):
            out_path = os.path.join(out_dir, fname)
            with open(out_path, "w", encoding="utf-8", newline="\n") as fh:
                fh.write(content)
            print("wrote %s" % os.path.relpath(out_path, source_dir))


def main(argv):
    if len(argv) != 3:
        sys.stderr.write(
            "usage: gen_camera_projection.py <source_dir> <out_dir>\n"
        )
        return 2
    source_dir, out_dir = argv[1], argv[2]
    try:
        generate(source_dir, out_dir)
    except (OSError, SourceError, json.JSONDecodeError) as exc:
        sys.stderr.write("gen_camera_projection: %s\n" % exc)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
