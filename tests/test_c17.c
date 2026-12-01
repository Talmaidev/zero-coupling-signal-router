#include <stdatomic.h>
#include <stdint.h>

_Static_assert(__STDC_VERSION__ >= 201710L,
               "ZCSR requires C17 or newer");

static _Thread_local int tls_value = 3;

int main(void)
{
    _Atomic int counter = 0;

    atomic_fetch_add_explicit(&counter, 2, memory_order_relaxed);
    if (atomic_load_explicit(&counter, memory_order_relaxed) != 2) {
        return 1;
    }
    if (tls_value != 3) {
        return 1;
    }
    return 0;
}
