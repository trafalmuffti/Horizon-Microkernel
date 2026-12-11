/* Only reached for pre-GCC-3 compilers (see include/stdarg.h);
 * defined in terms of the builtins so it is correct for the
 * RISC-V calling convention, where arguments arrive in registers. */
typedef __builtin_va_list va_list;

#define va_start(v,l) __builtin_va_start(v,l)
#define va_end(v)     __builtin_va_end(v)
#define va_arg(v,l)   __builtin_va_arg(v,l)
#define va_copy(d,s)  __builtin_va_copy(d,s)
