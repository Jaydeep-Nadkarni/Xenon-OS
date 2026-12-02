/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — single-producer / single-consumer byte ring.
 *
 * Hands bytes from an interrupt handler (producer) to normal context
 * (consumer) without locks or masking interrupts. Each index is written by
 * exactly one side; release/acquire ordering makes the byte visible before
 * the index that publishes it. Indices run freely and wrap modulo 2^32;
 * capacity is a power of two, so (head - tail) is the fill level.
 *
 * A full ring drops the new byte and counts it; the drop count is reported
 * (`irqinfo`) instead of losing data silently.
 */
#ifndef XENON_RINGBUF_H
#define XENON_RINGBUF_H

#include <stdbool.h>
#include <stdint.h>

#define RINGBUF_CAPACITY 256u   /* power of two */

struct ringbuf {
    uint32_t head;      /* written by the producer */
    uint32_t tail;      /* written by the consumer */
    uint32_t dropped;   /* written by the producer */
    uint8_t data[RINGBUF_CAPACITY];
};

_Static_assert((RINGBUF_CAPACITY & (RINGBUF_CAPACITY - 1)) == 0, "capacity: power of two");

static inline void ringbuf_init(struct ringbuf *r)
{
    r->head = r->tail = r->dropped = 0;
}

/* Producer side. Returns false (and counts a drop) if the ring is full. */
static inline bool ringbuf_push(struct ringbuf *r, uint8_t byte)
{
    uint32_t head = r->head;    /* only the producer writes head */
    uint32_t tail = __atomic_load_n(&r->tail, __ATOMIC_ACQUIRE);
    if (head - tail == RINGBUF_CAPACITY) {
        __atomic_store_n(&r->dropped, r->dropped + 1, __ATOMIC_RELAXED);
        return false;
    }
    r->data[head & (RINGBUF_CAPACITY - 1)] = byte;
    __atomic_store_n(&r->head, head + 1, __ATOMIC_RELEASE);
    return true;
}

/* Consumer side. Returns -1 if empty. */
static inline int ringbuf_pop(struct ringbuf *r)
{
    uint32_t tail = r->tail;    /* only the consumer writes tail */
    uint32_t head = __atomic_load_n(&r->head, __ATOMIC_ACQUIRE);
    if (head == tail)
        return -1;
    uint8_t byte = r->data[tail & (RINGBUF_CAPACITY - 1)];
    __atomic_store_n(&r->tail, tail + 1, __ATOMIC_RELEASE);
    return byte;
}

static inline bool ringbuf_empty(const struct ringbuf *r)
{
    return __atomic_load_n(&r->head, __ATOMIC_ACQUIRE) ==
           __atomic_load_n(&r->tail, __ATOMIC_ACQUIRE);
}

static inline uint32_t ringbuf_dropped(const struct ringbuf *r)
{
    return __atomic_load_n(&r->dropped, __ATOMIC_RELAXED);
}

#endif /* XENON_RINGBUF_H */
