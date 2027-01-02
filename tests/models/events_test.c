#include <assert.h>
#include "events.h"

int main(void)
{
    static XzHistory h;
    uint8_t data[2] = {0, 5};
    for (unsigned i = 0; i < XZ_HISTORY + 2; i++) {
        data[0] = i;
        xz_record(&h, i / 2, 7, "erp", data, 2, i, 3);
    }
    assert(h.total == XZ_HISTORY + 2);
    const XzEvent *first = xz_event(&h, 2);
    assert(first->ns == 1 && first->generation == 7 && first->data[0] == 2);
    assert(xz_event(&h, 3)->ns == first->ns);
    assert(xz_event(&h, h.total - 1)->accepted == XZ_HISTORY + 1);
    return 0;
}
