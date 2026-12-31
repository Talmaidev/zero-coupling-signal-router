/* modules/collision/collision_3d.c — 3D query primitives.
 * Pure functions, no state, no heap, no file I/O. */
#include "zcsr/collision_3d.h"

#include <math.h>

static bool col3_finite(float v) { return isfinite(v) != 0; }

static bool col3_vec_valid(zcsr_col_vec3 v) {
    return col3_finite(v.x) && col3_finite(v.y) && col3_finite(v.z);
}

static bool col3_box_valid(zcsr_col_aabb3 b) {
    if (!col3_vec_valid(b.min) || !col3_vec_valid(b.max)) return false;
    return b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z;
}

static bool col3_sphere_valid(zcsr_col_sphere3 s) {
    return col3_vec_valid(s.center) && col3_finite(s.radius) && s.radius > 0.0f;
}

static bool col3_capsule_valid(zcsr_col_capsule3 c) {
    return col3_vec_valid(c.a) && col3_vec_valid(c.b) &&
           col3_finite(c.radius) && c.radius > 0.0f;
}

static bool col3_ray_valid(zcsr_col_ray3 r) {
    float len2;
    if (!col3_vec_valid(r.origin) || !col3_vec_valid(r.direction) ||
        !col3_finite(r.maximum_distance) || r.maximum_distance <= 0.0f) return false;
    len2 = r.direction.x * r.direction.x + r.direction.y * r.direction.y +
           r.direction.z * r.direction.z;
    return len2 > 0.0f && col3_finite(len2);
}

static zcsr_col_vec3 col3_sub(zcsr_col_vec3 a, zcsr_col_vec3 b) {
    zcsr_col_vec3 r;
    r.x = a.x - b.x; r.y = a.y - b.y; r.z = a.z - b.z;
    return r;
}

static float col3_dot(zcsr_col_vec3 a, zcsr_col_vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static float col3_len(zcsr_col_vec3 a) { return sqrtf(col3_dot(a, a)); }

static float col3_clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static zcsr_col_vec3 col3_closest_on_segment(zcsr_col_vec3 p, zcsr_col_vec3 a,
                                             zcsr_col_vec3 b) {
    zcsr_col_vec3 d = col3_sub(b, a);
    float len2 = col3_dot(d, d);
    float t;
    if (len2 <= 0.0f) return a;
    t = col3_clampf(col3_dot(col3_sub(p, a), d) / len2, 0.0f, 1.0f);
    {
        zcsr_col_vec3 r;
        r.x = a.x + d.x * t; r.y = a.y + d.y * t; r.z = a.z + d.z * t;
        return r;
    }
}

static zcsr_col_vec3 col3_closest_on_box(zcsr_col_vec3 p, zcsr_col_aabb3 b) {
    zcsr_col_vec3 r;
    r.x = col3_clampf(p.x, b.min.x, b.max.x);
    r.y = col3_clampf(p.y, b.min.y, b.max.y);
    r.z = col3_clampf(p.z, b.min.z, b.max.z);
    return r;
}

bool zcsr_col_aabb3_intersect(zcsr_col_aabb3 a, zcsr_col_aabb3 b) {
    if (!col3_box_valid(a) || !col3_box_valid(b)) return false;
    return a.min.x < b.max.x && a.max.x > b.min.x &&
           a.min.y < b.max.y && a.max.y > b.min.y &&
           a.min.z < b.max.z && a.max.z > b.min.z;
}

bool zcsr_col_aabb3_contains_point(zcsr_col_aabb3 box, zcsr_col_vec3 p) {
    if (!col3_box_valid(box) || !col3_vec_valid(p)) return false;
    return p.x >= box.min.x && p.x < box.max.x &&
           p.y >= box.min.y && p.y < box.max.y &&
           p.z >= box.min.z && p.z < box.max.z;
}

static bool col3_ray_slab(zcsr_col_ray3 ray, zcsr_col_vec3 bmin, zcsr_col_vec3 bmax,
                          float *out_distance) {
    float tmin = 0.0f;
    float tmax = ray.maximum_distance;
    int axis;
    for (axis = 0; axis < 3; axis++) {
        float o = axis == 0 ? ray.origin.x : (axis == 1 ? ray.origin.y : ray.origin.z);
        float d = axis == 0 ? ray.direction.x : (axis == 1 ? ray.direction.y : ray.direction.z);
        float lo = axis == 0 ? bmin.x : (axis == 1 ? bmin.y : bmin.z);
        float hi = axis == 0 ? bmax.x : (axis == 1 ? bmax.y : bmax.z);
        if (fabsf(d) < 1e-20f) {
            if (o < lo || o > hi) return false;
            continue;
        }
        {
            float t1 = (lo - o) / d;
            float t2 = (hi - o) / d;
            if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; }
            if (t1 > tmin) tmin = t1;
            if (t2 < tmax) tmax = t2;
            if (tmin > tmax) return false;
        }
    }
    if (tmin < 0.0f) tmin = 0.0f;
    if (tmin > ray.maximum_distance) return false;
    if (out_distance) *out_distance = tmin;
    return true;
}

bool zcsr_col_ray3_aabb(zcsr_col_ray3 ray, zcsr_col_aabb3 box, float *out_distance) {
    if (!col3_ray_valid(ray) || !col3_box_valid(box)) return false;
    /* Degenerate box (thin plane/point) still tests through the slab path. */
    return col3_ray_slab(ray, box.min, box.max, out_distance);
}

bool zcsr_col_ray3_sphere(zcsr_col_ray3 ray, zcsr_col_sphere3 sphere, float *out_distance) {
    zcsr_col_vec3 oc;
    float a, b, c, disc, t;
    if (!col3_ray_valid(ray) || !col3_sphere_valid(sphere)) return false;
    oc = col3_sub(ray.origin, sphere.center);
    c = col3_dot(oc, oc) - sphere.radius * sphere.radius;
    if (c <= 0.0f) {
        if (out_distance) *out_distance = 0.0f;
        return true;
    }
    a = col3_dot(ray.direction, ray.direction);
    b = 2.0f * col3_dot(oc, ray.direction);
    disc = b * b - 4.0f * a * c;
    if (disc < 0.0f) return false;
    t = (-b - sqrtf(disc)) / (2.0f * a);
    if (t < 0.0f) t = (-b + sqrtf(disc)) / (2.0f * a);
    if (t < 0.0f || t > ray.maximum_distance) return false;
    if (out_distance) *out_distance = t;
    return true;
}

bool zcsr_col_ray3_capsule(zcsr_col_ray3 ray, zcsr_col_capsule3 capsule, float *out_distance) {
    float best = 0.0f;
    bool hit = false;
    float r;
    if (!col3_ray_valid(ray) || !col3_capsule_valid(capsule)) return false;
    r = capsule.radius;
    /* Origin inside capsule -> distance 0. */
    {
        zcsr_col_vec3 cp = col3_closest_on_segment(ray.origin, capsule.a, capsule.b);
        zcsr_col_vec3 diff = col3_sub(ray.origin, cp);
        if (col3_dot(diff, diff) <= r * r) {
            if (out_distance) *out_distance = 0.0f;
            return true;
        }
    }
    /* End spheres. */
    {
        zcsr_col_sphere3 s;
        float t;
        s.center = capsule.a; s.radius = r;
        if (zcsr_col_ray3_sphere(ray, s, &t) && t <= ray.maximum_distance) {
            best = t; hit = true;
        }
        s.center = capsule.b;
        if (zcsr_col_ray3_sphere(ray, s, &t) && t <= ray.maximum_distance) {
            if (!hit || t < best) { best = t; hit = true; }
        }
    }
    /* Finite cylinder between a and b. */
    {
        zcsr_col_vec3 ab = col3_sub(capsule.b, capsule.a);
        float len = col3_len(ab);
        zcsr_col_vec3 u;
        zcsr_col_vec3 oa, op, dp;
        float oau, dau, a, b, c, disc;
        if (len > 1e-12f) {
            u.x = ab.x / len; u.y = ab.y / len; u.z = ab.z / len;
            oa = col3_sub(ray.origin, capsule.a);
            oau = col3_dot(oa, u);
            dau = col3_dot(ray.direction, u);
            op.x = oa.x - u.x * oau; op.y = oa.y - u.y * oau; op.z = oa.z - u.z * oau;
            dp.x = ray.direction.x - u.x * dau;
            dp.y = ray.direction.y - u.y * dau;
            dp.z = ray.direction.z - u.z * dau;
            a = col3_dot(dp, dp);
            b = 2.0f * col3_dot(op, dp);
            c = col3_dot(op, op) - r * r;
            if (a > 1e-20f) {
                disc = b * b - 4.0f * a * c;
                if (disc >= 0.0f) {
                    float sq = sqrtf(disc);
                    float roots[2];
                    int i;
                    roots[0] = (-b - sq) / (2.0f * a);
                    roots[1] = (-b + sq) / (2.0f * a);
                    for (i = 0; i < 2; i++) {
                        float t = roots[i];
                        float s;
                        if (t < 0.0f || t > ray.maximum_distance) continue;
                        s = oau + t * dau;
                        if (s < 0.0f || s > len) continue;
                        if (!hit || t < best) { best = t; hit = true; }
                    }
                }
            } else if (c <= 0.0f) {
                /* Ray parallel to the axis and inside the cylinder radius:
                 * the end spheres cover the entry; nothing extra needed. */
            }
        }
    }
    if (!hit) return false;
    if (out_distance) *out_distance = best;
    return true;
}

bool zcsr_col_sphere3_aabb3_intersect(zcsr_col_sphere3 sphere, zcsr_col_aabb3 box) {
    zcsr_col_vec3 c, d;
    if (!col3_sphere_valid(sphere) || !col3_box_valid(box)) return false;
    c = col3_closest_on_box(sphere.center, box);
    d = col3_sub(sphere.center, c);
    return col3_dot(d, d) <= sphere.radius * sphere.radius;
}

bool zcsr_col_capsule3_sphere3_intersect(zcsr_col_capsule3 capsule, zcsr_col_sphere3 sphere) {
    zcsr_col_vec3 cp, d;
    float rr;
    if (!col3_capsule_valid(capsule) || !col3_sphere_valid(sphere)) return false;
    cp = col3_closest_on_segment(sphere.center, capsule.a, capsule.b);
    d = col3_sub(sphere.center, cp);
    rr = capsule.radius + sphere.radius;
    return col3_dot(d, d) <= rr * rr;
}

/* Distance squared between a point on segment a-b and the box, minimized over
 * t in [0, 1] with a deterministic ternary search on the convex function. */
static float col3_segment_box_dist2(zcsr_col_capsule3 capsule, zcsr_col_aabb3 box) {
    float lo = 0.0f, hi = 1.0f;
    zcsr_col_vec3 d = col3_sub(capsule.b, capsule.a);
    int i;
    for (i = 0; i < 80; i++) {
        float m1 = lo + (hi - lo) / 3.0f;
        float m2 = hi - (hi - lo) / 3.0f;
        zcsr_col_vec3 p1, p2, c1, c2, e1, e2;
        float f1, f2;
        p1.x = capsule.a.x + d.x * m1; p1.y = capsule.a.y + d.y * m1; p1.z = capsule.a.z + d.z * m1;
        p2.x = capsule.a.x + d.x * m2; p2.y = capsule.a.y + d.y * m2; p2.z = capsule.a.z + d.z * m2;
        c1 = col3_closest_on_box(p1, box);
        c2 = col3_closest_on_box(p2, box);
        e1 = col3_sub(p1, c1); e2 = col3_sub(p2, c2);
        f1 = col3_dot(e1, e1); f2 = col3_dot(e2, e2);
        if (f1 <= f2) hi = m2; else lo = m1;
    }
    {
        float t = (lo + hi) * 0.5f;
        zcsr_col_vec3 p, c, e;
        p.x = capsule.a.x + d.x * t; p.y = capsule.a.y + d.y * t; p.z = capsule.a.z + d.z * t;
        c = col3_closest_on_box(p, box);
        e = col3_sub(p, c);
        return col3_dot(e, e);
    }
}

bool zcsr_col_capsule3_aabb3_intersect(zcsr_col_capsule3 capsule, zcsr_col_aabb3 box) {
    if (!col3_capsule_valid(capsule) || !col3_box_valid(box)) return false;
    return col3_segment_box_dist2(capsule, box) <= capsule.radius * capsule.radius;
}

bool zcsr_col_aabb3_sweep(zcsr_col_aabb3 moving_box, zcsr_col_vec3 velocity,
                          zcsr_col_aabb3 fixed_box, float *out_time) {
    float tmin = 0.0f, tmax = 1.0f;
    int axis;
    if (!col3_box_valid(moving_box) || !col3_box_valid(fixed_box) ||
        !col3_vec_valid(velocity)) return false;
    if (zcsr_col_aabb3_intersect(moving_box, fixed_box)) {
        if (out_time) *out_time = 0.0f;
        return true;
    }
    for (axis = 0; axis < 3; axis++) {
        float mn = axis == 0 ? moving_box.min.x : (axis == 1 ? moving_box.min.y : moving_box.min.z);
        float mx = axis == 0 ? moving_box.max.x : (axis == 1 ? moving_box.max.y : moving_box.max.z);
        float fn = axis == 0 ? fixed_box.min.x : (axis == 1 ? fixed_box.min.y : fixed_box.min.z);
        float fx = axis == 0 ? fixed_box.max.x : (axis == 1 ? fixed_box.max.y : fixed_box.max.z);
        float v = axis == 0 ? velocity.x : (axis == 1 ? velocity.y : velocity.z);
        if (fabsf(v) < 1e-20f) {
            if (mx < fn || mn > fx) return false;
            continue;
        }
        {
            float t0 = (fn - mx) / v; /* entering contact */
            float t1 = (fx - mn) / v; /* leaving contact */
            if (t0 > t1) { float tmp = t0; t0 = t1; t1 = tmp; }
            if (t0 > tmin) tmin = t0;
            if (t1 < tmax) tmax = t1;
            if (tmin > tmax) return false;
        }
    }
    if (tmin > 1.0f || tmax < 0.0f) return false;
    if (tmin < 0.0f) tmin = 0.0f;
    if (out_time) *out_time = tmin;
    return true;
}

static float col3_point_box_dist2(zcsr_col_vec3 p, zcsr_col_aabb3 box) {
    zcsr_col_vec3 c = col3_closest_on_box(p, box);
    zcsr_col_vec3 d = col3_sub(p, c);
    return col3_dot(d, d);
}

bool zcsr_col_sphere3_sweep_aabb3(zcsr_col_sphere3 sphere, zcsr_col_vec3 velocity,
                                  zcsr_col_aabb3 box, float *out_time) {
    float r2;
    float t_star = 0.0f;
    float best;
    float lo, hi;
    int i;
    if (!col3_sphere_valid(sphere) || !col3_box_valid(box) ||
        !col3_vec_valid(velocity)) return false;
    r2 = sphere.radius * sphere.radius;
    /* Contact iff distance(center + v t, box) <= radius. The squared distance
     * along the segment is convex, so ternary-search its minimum, then bisect
     * the first crossing. This handles rounded-box corners exactly. */
    {
        float g0 = col3_point_box_dist2(sphere.center, box) - r2;
        if (g0 <= 0.0f) {
            if (out_time) *out_time = 0.0f;
            return true;
        }
    }
    if (col3_len(velocity) <= 1e-20f) return false;
    {
        float a = 0.0f, b = 1.0f;
        for (i = 0; i < 80; i++) {
            float m1 = a + (b - a) / 3.0f;
            float m2 = b - (b - a) / 3.0f;
            zcsr_col_vec3 p1 = { sphere.center.x + velocity.x * m1,
                                 sphere.center.y + velocity.y * m1,
                                 sphere.center.z + velocity.z * m1 };
            zcsr_col_vec3 p2 = { sphere.center.x + velocity.x * m2,
                                 sphere.center.y + velocity.y * m2,
                                 sphere.center.z + velocity.z * m2 };
            if (col3_point_box_dist2(p1, box) <= col3_point_box_dist2(p2, box))
                b = m2;
            else
                a = m1;
        }
        t_star = 0.5f * (a + b);
    }
    {
        zcsr_col_vec3 p = { sphere.center.x + velocity.x * t_star,
                            sphere.center.y + velocity.y * t_star,
                            sphere.center.z + velocity.z * t_star };
        best = col3_point_box_dist2(p, box) - r2;
    }
    if (best > 0.0f) return false;
    /* g(0) > 0 and g(t_star) <= 0: bisect the crossing on [0, t_star]. */
    lo = 0.0f;
    hi = t_star;
    for (i = 0; i < 60; i++) {
        float mid = 0.5f * (lo + hi);
        zcsr_col_vec3 p = { sphere.center.x + velocity.x * mid,
                            sphere.center.y + velocity.y * mid,
                            sphere.center.z + velocity.z * mid };
        if (col3_point_box_dist2(p, box) - r2 <= 0.0f)
            hi = mid;
        else
            lo = mid;
    }
    if (out_time) *out_time = hi;
    return true;
}
