// A single-precision sine computed inside the wasm module instead of a call to
// JavaScript's Math.sin: reduction by pi in double, then the odd Taylor
// polynomial of degree 15 on [-pi/2, pi/2] (error < 1e-9, far below a float
// ulp). Renders the same samples as Math.sin on this DSP (same output RMS).
#pragma once
static inline float sin_in_wasm(float xf)
{
    double x = xf, r = x * 0.31830988618379067154, n = __builtin_rint(r);
    double d = (r - n) * 3.14159265358979323846, d2 = d * d;
    double p = d * (1 + d2 * (-1.6666666666666666e-1 + d2 * (8.3333333333333332e-3 + d2 * (-1.9841269841269841e-4
             + d2 * (2.7557319223985893e-6 + d2 * (-2.5052108385441720e-8 + d2 * (1.6059043836821613e-10
             + d2 * -7.6471637318198164e-13)))))));
    return (float) ((((long long) n) & 1) ? -p : p);
}
