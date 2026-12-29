#ifndef SI_COMPAT_FIELD_H
#define SI_COMPAT_FIELD_H

/* A wider field can consume padding without changing the initializer bytes.
 * The SDK's offsetof is not a C11 constant expression. */
#define FIELD(record, member, type, offset)                                                        \
    _Static_assert(__builtin_offsetof(struct record, member) == (offset) &&                        \
                       _Generic(((struct record *)0)->member, type: 1, default: 0),                \
                   #record "." #member)

#endif
