/* What JieLi's compiler has built in, for clang-tidy, which does not know the
 * target. The Makefile includes this in front of every source it checks. */
#ifndef SI_LINT_H
#define SI_LINT_H

#define __builtin_pi32v2_cli()      ((void)0)
#define __builtin_pi32v2_csync()    ((void)0)
#define __builtin_pi32v2_nop()      ((void)0)
#define __builtin_pi32v2_clz(value) __builtin_clz(value)

#endif
