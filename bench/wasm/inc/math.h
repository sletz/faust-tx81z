// The <math.h> of the C++ -> wasm build (no libc): the transcendental
// functions are imported from JavaScript (env.sinf...), as the Faust wasm
// backends do, the rest maps to wasm instructions. With -DSIN_IN_WASM, sinf is
// computed inside the module instead (sin_in_wasm.h).
#pragma once
#define WIMPORT(n) __attribute__((import_module("env"), import_name(#n)))
#ifdef SIN_IN_WASM
#include "../sin_in_wasm.h"
static inline float sinf(float x) { return sin_in_wasm(x); }
#endif
extern "C" {
#ifndef SIN_IN_WASM
WIMPORT(sinf) float sinf(float);
#endif
WIMPORT(cosf) float cosf(float);
WIMPORT(fmodf) float fmodf(float, float); WIMPORT(expf) float expf(float);
WIMPORT(exp2f) float exp2f(float); WIMPORT(powf) float powf(float, float);
WIMPORT(logf) float logf(float); WIMPORT(log10f) float log10f(float);
WIMPORT(tanf) float tanf(float); WIMPORT(fmaf) float fmaf(float, float, float);
double fmod(double, double); long double fmodl(long double, long double);
WIMPORT(remainderf) float remainderf(float, float);
}
static inline float fabsf(float x) { return __builtin_fabsf(x); }
static inline float fminf(float a, float b) { return a != a ? b : b != b ? a : (b < a ? b : a); }
static inline float fmaxf(float a, float b) { return a != a ? b : b != b ? a : (a < b ? b : a); }
static inline float floorf(float x) { return __builtin_floorf(x); }
static inline float ceilf(float x) { return __builtin_ceilf(x); }
static inline float truncf(float x) { return __builtin_truncf(x); }
static inline float rintf(float x) { return __builtin_rintf(x); }
static inline float sqrtf(float x) { return __builtin_sqrtf(x); }
static inline float copysignf(float a, float b) { return __builtin_copysignf(a, b); }
static inline float roundf(float x) { return __builtin_copysignf(__builtin_floorf(__builtin_fabsf(x) + 0.5f), x); }
#define signbit(x) __builtin_signbit(x)
double fmax(double, double); double fmin(double, double); long double fmaxl(long double, long double); long double fminl(long double, long double);
double fabs(double); double copysign(double, double); double rint(double); double floor(double); double sqrt(double);
