/* SPDX-License-Identifier: MIT
 * Single board, serialized by the BQL. Readers never consume a slot. */
#ifndef XZ_EVENTS_H
#define XZ_EVENTS_H
#ifdef XZ_HOST_TEST
#include <stdint.h>
#include <string.h>
#endif

#define XZ_HISTORY 600
#define XZ_EVENT_BYTES 256

typedef struct {
    int64_t ns;
    uint32_t generation, accepted, refused;
    const char *link; /* board lifetime */
    unsigned size;
    uint8_t data[XZ_EVENT_BYTES];
} XzEvent;

typedef struct {
    uint64_t total;
    XzEvent records[XZ_HISTORY];
} XzHistory;

static inline void xz_record(XzHistory *h, int64_t ns, uint32_t generation,
                             const char *link, const uint8_t *data, unsigned size,
                             uint32_t accepted, uint32_t refused)
{
    XzEvent *e = &h->records[h->total++ % XZ_HISTORY];
    e->ns = ns;
    e->generation = generation;
    e->link = link;
    e->accepted = accepted;
    e->refused = refused;
    e->size = size;
    assert(size <= sizeof(e->data));
    memcpy(e->data, data, size);
}

static inline const XzEvent *xz_event(const XzHistory *h, uint64_t seq)
{
    assert(seq < h->total && h->total - seq <= XZ_HISTORY);
    return &h->records[seq % XZ_HISTORY];
}
#endif
