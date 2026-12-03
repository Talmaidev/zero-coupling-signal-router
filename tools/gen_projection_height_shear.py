#!/usr/bin/env python3
"""Generate the height-shear projection header from projection/height_shear.proj.

The .proj file is the only formula source. This script does NOT evaluate
constants, fold expressions, or synthesize a matrix; it parses name = expression
lines and emits the same expression tree as C and as one GLSL function. The
generated header is checked into the build tree, never into the source tree.

Usage:
  python tools/gen_projection_height_shear.py <input.proj> <output.h>
"""
import re
import sys

C_FUNCS = {
    "forward_2d": (
        "zcsr_projection_height_shear_forward_2d",
        ("wx", "wy", "cx", "cy", "ppu", "vw", "vh"),
        ("sx", "sy"),
    ),
    "forward_height_shear": (
        "zcsr_projection_height_shear_forward_height_shear",
        ("wx", "wy", "wz", "cx", "cy", "ppu", "k", "vw", "vh"),
        ("sx", "sy"),
    ),
    "inverse_ground": (
        "zcsr_projection_height_shear_inverse_ground",
        ("sx", "sy", "cx", "cy", "ppu", "vw", "vh"),
        ("wx", "wy"),
    ),
    "inverse_known_height": (
        "zcsr_projection_height_shear_inverse_known_height",
        ("sx", "sy", "wz", "cx", "cy", "ppu", "k", "vw", "vh"),
        ("wx", "wy"),
    ),
}


def parse_projection(path):
    sections = {}
    current = None
    with open(path, "r", encoding="utf-8") as handle:
        for raw in handle:
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            if line.startswith("section "):
                current = line.split(None, 1)[1].strip()
                if current in sections:
                    raise ValueError("duplicate section: " + current)
                sections[current] = {}
                continue
            if current is None:
                if line.startswith("projection "):
                    continue
                raise ValueError("assignment outside a section: " + line)
            if "=" not in line:
                raise ValueError("expected name = expression: " + line)
            name, expr = line.split("=", 1)
            name = name.strip()
            expr = expr.strip()
            if not name or not expr:
                raise ValueError("empty assignment: " + line)
            if name in sections[current]:
                raise ValueError("duplicate formula in %s: %s" % (current, name))
            sections[current][name] = expr
    for section, (_, inputs, outputs) in C_FUNCS.items():
        if section not in sections:
            raise ValueError("missing section: " + section)
        for name in outputs:
            if name not in sections[section]:
                raise ValueError("section %s missing %s" % (section, name))
    return sections


def c_expression(expr):
    # Keep the expression textual. The only numeric literals in the .proj are
    # decimal halves; C gets an explicit float suffix so /W4 does not promote
    # the expression to double, while GLSL keeps the plain literal.
    return re.sub(r"(?<![A-Za-z0-9_])(\d+\.\d+)(?![A-Za-z0-9_])",
                  r"\1f", expr)


def emit_c(sections, out):
    out.append("/* Generated from projection/height_shear.proj. Do not edit. */")
    for section, (name, inputs, outputs) in C_FUNCS.items():
        args = ",\n        ".join("float " + arg for arg in inputs)
        out_args = ",\n        ".join("float* out_" + arg for arg in outputs)
        out.append("static inline void %s(\n        %s,\n        %s)" %
                   (name, args, out_args))
        out.append("{")
        for key in outputs:
            out.append("    *out_%s = %s;" % (key, c_expression(sections[section][key])))
        out.append("}")
        out.append("")


def emit_glsl(sections, out):
    forward = sections["forward_height_shear"]
    out.append("#define ZCSR_PROJECTION_HEIGHT_SHEAR_GLSL \\")
    out.append('    "vec2 zcsr_projection_height_shear_forward(vec3 world, vec2 cam, float ppu, float k, vec2 view) {\\n" \\')
    for var, expr in (
        ("wx", "world.x"),
        ("wy", "world.y"),
        ("wz", "world.z"),
        ("cx", "cam.x"),
        ("cy", "cam.y"),
        ("vw", "view.x"),
        ("vh", "view.y"),
    ):
        out.append('    "    float %s = %s;\\n" \\' % (var, expr))
    out.append('    "    float sx = %s;\\n" \\' % forward["sx"])
    out.append('    "    float sy = %s;\\n" \\' % forward["sy"])
    out.append('    "    return vec2(sx, sy);\\n" \\')
    out.append('    "}\\n"')


def main(argv):
    if len(argv) != 3:
        raise SystemExit("usage: gen_projection_height_shear.py <input.proj> <output.h>")
    sections = parse_projection(argv[1])
    lines = []
    lines.append("#ifndef ZCSR_PROJECTION_HEIGHT_SHEAR_H")
    lines.append("#define ZCSR_PROJECTION_HEIGHT_SHEAR_H")
    lines.append("")
    emit_c(sections, lines)
    emit_glsl(sections, lines)
    lines.append("")
    lines.append("#endif /* ZCSR_PROJECTION_HEIGHT_SHEAR_H */")
    with open(argv[2], "w", encoding="utf-8", newline="\n") as handle:
        handle.write("\n".join(lines) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
