/* Division de 64 bits para compilar con clang + ld.lld, que no trae libgcc.
 * Con arm-none-eabi-gcc este archivo NO se compila: se usa -lgcc.
 * ABI (RTABI de ARM): n en r0:r1, d en r2:r3 -> cociente en r0:r1, resto en r2:r3.
 * d == 0 devuelve cociente 0 y resto n (libgcc llama a __aeabi_ldiv0, que vuelve). */
typedef unsigned int u32;
typedef unsigned long long u64;
typedef long long i64;

__attribute__((used, noinline)) u64 v2k_udivmod64(u64 n, u64 d, u64 *rem) {
    if (d == 0u) { *rem = n; return 0u; }
    u32 nh = (u32)(n >> 32), dh = (u32)(d >> 32);
    if (nh == 0u && dh == 0u) {
        u32 a = (u32)n, b = (u32)d, q = a / b;
        *rem = a - q * b;
        return q;
    }
    if (n < d) { *rem = n; return 0u; }
    u32 lzn = nh ? (u32)__builtin_clz(nh) : 32u + (u32)__builtin_clz((u32)n);
    u32 lzd = dh ? (u32)__builtin_clz(dh) : 32u + (u32)__builtin_clz((u32)d);
    u32 sh = lzd - lzn;
    d <<= sh;
    u64 q = 0u;
    for (;;) {
        q <<= 1;
        if (n >= d) { n -= d; q |= 1u; }
        if (sh-- == 0u) break;
        d >>= 1;
    }
    *rem = n;
    return q;
}

__attribute__((used, noinline)) i64 v2k_divmod64(i64 n, i64 d, i64 *rem) {
    u64 un = (n < 0) ? 0u - (u64)n : (u64)n;
    u64 ud = (d < 0) ? 0u - (u64)d : (u64)d;
    u64 ur;
    u64 uq = v2k_udivmod64(un, ud, &ur);
    *rem = (n < 0) ? (i64)(0u - ur) : (i64)ur;
    return ((n < 0) != (d < 0)) ? (i64)(0u - uq) : (i64)uq;
}

#define V2K_WRAP(name, impl)                                   \
    __attribute__((naked, used)) void name(void) {             \
        __asm__ volatile(                                      \
            ".syntax unified\n\t"                              \
            "push {r4, lr}\n\t"                                \
            "sub  sp, #16\n\t"                                 \
            "add  r4, sp, #8\n\t"                              \
            "str  r4, [sp]\n\t"                                \
            "bl   " #impl "\n\t"                               \
            "ldrd r2, r3, [sp, #8]\n\t"                        \
            "add  sp, #16\n\t"                                 \
            "pop  {r4, pc}\n\t");                              \
    }

V2K_WRAP(__aeabi_uldivmod, v2k_udivmod64)
V2K_WRAP(__aeabi_ldivmod, v2k_divmod64)

__attribute__((used)) void __aeabi_memcpy(void *dst, const void *src, u32 n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
}

__attribute__((used)) void __aeabi_memcpy4(void *dst, const void *src, u32 n) {
    __aeabi_memcpy(dst, src, n);
}

__attribute__((used)) void __aeabi_memcpy8(void *dst, const void *src, u32 n) {
    __aeabi_memcpy(dst, src, n);
}
