// env._sinf and env._fmodf as wasm functions, merged by wasm-merge into the
// modules of the Faust wasm backends so that they stop calling JavaScript.
#include "sin_in_wasm.h"
#define EXPORT(n) __attribute__((export_name(#n)))
EXPORT(_sinf) float sin_(float x) { return sin_in_wasm(x); }
// Exact when b == 1, the only divisor of this DSP (a - trunc(a)); valid for |a/b| < 2^53.
EXPORT(_fmodf) float fmod_(float a, float b) { double q = __builtin_trunc((double) a / b); return (float) ((double) a - q * b); }
