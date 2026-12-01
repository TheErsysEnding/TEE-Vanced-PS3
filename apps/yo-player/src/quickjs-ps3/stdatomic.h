// stdatomic.h - (V4.0.1 Age) the C11 atomics QuickJS's Atomics object is written with, for the Cell SDK's GCC 4.1.1,
// which has no <stdatomic.h>. Found only by QuickJS's own sources (genbuild.py: -I src/quickjs-ps3 for src/quickjs).
//
// Plain, NOT atomic: TEE Vanced runs QuickJS on one thread and never shares an ArrayBuffer, so Atomics.* on a
// SharedArrayBuffer is the only thing these could ever serve. The ops return the old value, as C11's do.
#ifndef QJS_PS3_STDATOMIC_H
#define QJS_PS3_STDATOMIC_H

#define _Atomic(T) T

#define qjs_ps3_fetch_op(p, v, op) ({ __typeof__(*(p)) _o = *(p); *(p) = (__typeof__(*(p)))(_o op (v)); _o; })
#define atomic_fetch_add(p, v) qjs_ps3_fetch_op(p, v, +)
#define atomic_fetch_sub(p, v) qjs_ps3_fetch_op(p, v, -)
#define atomic_fetch_and(p, v) qjs_ps3_fetch_op(p, v, &)
#define atomic_fetch_or(p, v)  qjs_ps3_fetch_op(p, v, |)
#define atomic_fetch_xor(p, v) qjs_ps3_fetch_op(p, v, ^)
#define atomic_exchange(p, v)  ({ __typeof__(*(p)) _o = *(p); *(p) = (v); _o; })
#define atomic_load(p)         (*(p))
#define atomic_store(p, v)     ((void)(*(p) = (v)))
#define atomic_compare_exchange_strong(p, e, d) \
   ({ int _r = *(p) == *(e); if (_r) *(p) = (d); else *(e) = *(p); _r; })

#endif
