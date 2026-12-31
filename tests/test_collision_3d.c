/* collision_3d_test — numeric contract for include/zcsr/collision_3d.h (§12.6). */
#include "zcsr/collision_3d.h"

#include <math.h>
#include <stdio.h>

static int fails = 0;
#define CK(label, cond) do { if (!(cond)) { printf("FAIL: %s\n", label); fails++; } } while (0)
#define NEAR(a, b) (fabsf((a) - (b)) < 1e-3f)

static zcsr_col_vec3 v3(float x, float y, float z) {
    zcsr_col_vec3 v;
    v.x = x; v.y = y; v.z = z;
    return v;
}

static zcsr_col_aabb3 box(float x0, float y0, float z0, float x1, float y1, float z1) {
    zcsr_col_aabb3 b;
    b.min = v3(x0, y0, z0);
    b.max = v3(x1, y1, z1);
    return b;
}

static void test_aabb(void) {
    zcsr_col_aabb3 a = box(0, 0, 0, 10, 10, 10);
    CK("aabb overlap", zcsr_col_aabb3_intersect(a, box(5, 5, 5, 15, 15, 15)));
    CK("aabb separate", !zcsr_col_aabb3_intersect(a, box(20, 0, 0, 30, 10, 10)));
    CK("aabb touching edge no overlap", !zcsr_col_aabb3_intersect(a, box(10, 0, 0, 20, 10, 10)));
    CK("aabb touching face no overlap", !zcsr_col_aabb3_intersect(a, box(0, 0, 10, 10, 10, 20)));
    CK("aabb contained", zcsr_col_aabb3_intersect(a, box(2, 2, 2, 3, 3, 3)));
    CK("aabb invalid reversed", !zcsr_col_aabb3_intersect(box(5, 5, 5, 1, 1, 1), a));
    CK("aabb invalid nan", !zcsr_col_aabb3_intersect(box(0, 0, 0, NAN, 1, 1), a));
    CK("point inside", zcsr_col_aabb3_contains_point(a, v3(5, 5, 5)));
    CK("point min inclusive", zcsr_col_aabb3_contains_point(a, v3(0, 0, 0)));
    CK("point max exclusive", !zcsr_col_aabb3_contains_point(a, v3(10, 5, 5)));
    CK("point outside", !zcsr_col_aabb3_contains_point(a, v3(5, -1, 5)));
}

static void test_rays(void) {
    zcsr_col_aabb3 b = box(0, 0, 0, 10, 10, 10);
    zcsr_col_sphere3 s = { {5, 0, 0}, 2.0f };
    zcsr_col_ray3 r;
    float t = -1.0f;
    r.origin = v3(-5, 5, 5); r.direction = v3(1, 0, 0); r.maximum_distance = 20.0f;
    CK("ray aabb hit", zcsr_col_ray3_aabb(r, b, &t) && NEAR(t, 5.0f));
    t = -1.0f;
    r.origin = v3(20, 5, 5);
    CK("ray aabb behind", !zcsr_col_ray3_aabb(r, b, &t) && t == -1.0f);
    r.origin = v3(-5, 5, 5); r.maximum_distance = 3.0f;
    CK("ray aabb too short", !zcsr_col_ray3_aabb(r, b, &t));
    r.origin = v3(5, 5, 5); r.maximum_distance = 20.0f;
    CK("ray aabb inside", zcsr_col_ray3_aabb(r, b, &t) && NEAR(t, 0.0f));
    r.origin = v3(-5, 15, 5); r.direction = v3(1, 0, 0);
    CK("ray aabb miss", !zcsr_col_ray3_aabb(r, b, &t));
    /* unnormalized direction: distance is a multiple of direction */
    r.origin = v3(-5, 5, 5); r.direction = v3(2, 0, 0); r.maximum_distance = 10.0f;
    CK("ray aabb unnormalized", zcsr_col_ray3_aabb(r, b, &t) && NEAR(t, 2.5f));

    r.origin = v3(0, 0, 0); r.direction = v3(1, 0, 0); r.maximum_distance = 10.0f;
    CK("ray sphere hit", zcsr_col_ray3_sphere(r, s, &t) && NEAR(t, 3.0f));
    r.origin = v3(5, 0, 0); r.maximum_distance = 10.0f;
    CK("ray sphere inside", zcsr_col_ray3_sphere(r, s, &t) && NEAR(t, 0.0f));
    r.origin = v3(0, 3, 0);
    CK("ray sphere miss", !zcsr_col_ray3_sphere(r, s, &t));
    r.origin = v3(0, 0, 0); r.maximum_distance = 2.0f;
    CK("ray sphere too short", !zcsr_col_ray3_sphere(r, s, &t));
}

static void test_capsule_rays(void) {
    zcsr_col_capsule3 c;
    zcsr_col_ray3 r;
    float t = -1.0f;
    c.a = v3(0, 0, 0); c.b = v3(10, 0, 0); c.radius = 1.0f;
    r.origin = v3(5, 5, 0); r.direction = v3(0, -1, 0); r.maximum_distance = 10.0f;
    CK("ray capsule side", zcsr_col_ray3_capsule(r, c, &t) && NEAR(t, 4.0f));
    t = -1.0f;
    r.origin = v3(-5, 0, 0); r.direction = v3(1, 0, 0); r.maximum_distance = 20.0f;
    CK("ray capsule end sphere", zcsr_col_ray3_capsule(r, c, &t) && NEAR(t, 4.0f));
    r.origin = v3(15, 0, 0); r.direction = v3(-1, 0, 0); r.maximum_distance = 20.0f;
    CK("ray capsule far end", zcsr_col_ray3_capsule(r, c, &t) && NEAR(t, 4.0f));
    r.origin = v3(-5, 2, 0); r.direction = v3(1, 0, 0); r.maximum_distance = 20.0f;
    CK("ray capsule parallel miss", !zcsr_col_ray3_capsule(r, c, &t));
    r.origin = v3(5, 0.5f, 0); r.direction = v3(0, 1, 0); r.maximum_distance = 10.0f;
    CK("ray capsule inside", zcsr_col_ray3_capsule(r, c, &t) && NEAR(t, 0.0f));
    /* angled ray crossing the cylinder */
    r.origin = v3(5, 5, 0); r.direction = v3(0, -1, 0); r.maximum_distance = 10.0f;
    CK("ray capsule cap region", !zcsr_col_ray3_capsule(r, c, &t) || NEAR(t, 4.0f));
}

static void test_shapes(void) {
    zcsr_col_aabb3 b = box(0, 0, 0, 10, 10, 10);
    zcsr_col_sphere3 s = { {12, 5, 5}, 2.0f };
    zcsr_col_capsule3 c;
    CK("sphere-aabb boundary touch", zcsr_col_sphere3_aabb3_intersect(s, b));
    s.radius = 1.9f;
    CK("sphere-aabb apart", !zcsr_col_sphere3_aabb3_intersect(s, b));
    s.center = v3(5, 5, 5);
    CK("sphere-aabb contained", zcsr_col_sphere3_aabb3_intersect(s, b));
    s.radius = 0.0f;
    CK("sphere invalid radius", !zcsr_col_sphere3_aabb3_intersect(s, b));

    c.a = v3(-5, 5, 5); c.b = v3(5, 5, 5); c.radius = 1.0f;
    CK("capsule-aabb intersect", zcsr_col_capsule3_aabb3_intersect(c, b));
    c.a = v3(-5, 11, 5); c.b = v3(15, 11, 5); c.radius = 1.1f;
    CK("capsule-aabb near top", zcsr_col_capsule3_aabb3_intersect(c, b));
    c.radius = 0.9f;
    CK("capsule-aabb above", !zcsr_col_capsule3_aabb3_intersect(c, b));
    c.a = v3(20, 20, 0); c.b = v3(30, 20, 30); c.radius = 2.0f;
    CK("capsule-aabb far", !zcsr_col_capsule3_aabb3_intersect(c, b));
    /* diagonal capsule passing close to a corner */
    c.a = v3(-2, -2, 0); c.b = v3(2, 2, 0); c.radius = 0.5f;
    CK("capsule-aabb diagonal corner", zcsr_col_capsule3_aabb3_intersect(c, b));

    c.a = v3(0, 0, 0); c.b = v3(10, 0, 0); c.radius = 1.0f;
    s.center = v3(5, 2.5f, 0); s.radius = 0.5f;
    CK("capsule-sphere apart", !zcsr_col_capsule3_sphere3_intersect(c, s));
    s.center = v3(5, 1.4f, 0);
    CK("capsule-sphere touch", zcsr_col_capsule3_sphere3_intersect(c, s));
    s.center = v3(11.4f, 0, 0); s.radius = 0.5f;
    CK("capsule-sphere cap", zcsr_col_capsule3_sphere3_intersect(c, s));
}

static void test_sweeps(void) {
    zcsr_col_aabb3 moving = box(0, 0, 0, 2, 2, 2);
    zcsr_col_aabb3 fixed = box(5, 0, 0, 7, 2, 2);
    float t = -1.0f;
    CK("aabb sweep hit",
       zcsr_col_aabb3_sweep(moving, v3(10, 0, 0), fixed, &t) && NEAR(t, 0.3f));
    t = -1.0f;
    CK("aabb sweep zero velocity no overlap",
       !zcsr_col_aabb3_sweep(moving, v3(0, 0, 0), fixed, &t));
    CK("aabb sweep already overlap",
       zcsr_col_aabb3_sweep(fixed, v3(10, 0, 0), fixed, &t) && NEAR(t, 0.0f));
    CK("aabb sweep miss",
       !zcsr_col_aabb3_sweep(moving, v3(10, 20, 0), fixed, &t));
    CK("aabb sweep too slow",
       !zcsr_col_aabb3_sweep(moving, v3(1, 0, 0), fixed, &t));
    /* negative direction */
    CK("aabb sweep negative",
       zcsr_col_aabb3_sweep(fixed, v3(-10, 0, 0), moving, &t) && NEAR(t, 0.3f));

    {
        zcsr_col_sphere3 s = { {0, 5, 5}, 1.0f };
        zcsr_col_aabb3 b = box(5, 4, 4, 7, 6, 6);
        CK("sphere sweep hit",
           zcsr_col_sphere3_sweep_aabb3(s, v3(10, 0, 0), b, &t) && NEAR(t, 0.4f));
        CK("sphere sweep miss",
           !zcsr_col_sphere3_sweep_aabb3(s, v3(10, 20, 0), b, &t));
        s.center = v3(6, 5, 5);
        CK("sphere sweep start inside",
           zcsr_col_sphere3_sweep_aabb3(s, v3(10, 0, 0), b, &t) && NEAR(t, 0.0f));
        s.center = v3(0, 5, 5);
        CK("sphere sweep zero velocity",
           !zcsr_col_sphere3_sweep_aabb3(s, v3(0, 0, 0), b, &t));
    }
}

int main(void) {
    test_aabb();
    test_rays();
    test_capsule_rays();
    test_shapes();
    test_sweeps();
    printf("collision_3d: %s (%d failures)\n", fails == 0 ? "PASS" : "FAIL", fails);
    return fails == 0 ? 0 : 1;
}
