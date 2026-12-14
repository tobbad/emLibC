/*
 * buffer_pool.c
 *
 *  Created on: Aug 1, 2025
 *      Author: badi
 */
#include "buffer_pool.h"
#include "buffer.h"
#include "common.h"
#include <assert.h>

buffer_pool_t *buffer_pool_new(uint8_t lcnt, uint8_t charCnt, b_type_e line_type, b_type_e type) {
    buffer_pool_t *bp = calloc(1, sizeof(buffer_pool_t));
    if (!bp) {
        printf("Can not allocate buffer_pool_t" NL);
        return NULL;
    }
    bp->type = type;
    if (bp->type == LINEAR) {
        bp->next = -1;
    }
    bp->buffer_cnt = lcnt;
    bp->buffer = calloc(bp->buffer_cnt, sizeof(buffer_t *));
    if (!bp->buffer) {
        free(bp);
        return NULL;
    }
    for (uint8_t i = 0; i < bp->buffer_cnt; i++) {
        buffer_t *buf = buffer_new(charCnt, LINEAR);
        bp->buffer[i] = buf;
        if (!bp->buffer[i]) {
            /* cleanup bei Fehler */
            for (uint8_t j = 0; j < i; j++) {
                buffer_free(bp->buffer[j]);
            }
            free(bp->buffer);
            free(bp);
            return NULL;
        }
        bp->buffer[i]->id = i;
    }
    return bp;
}

void buffer_pool_free(buffer_pool_t *pool) {
    if (!pool)
        return;

    for (uint8_t i = 0; i < pool->buffer_cnt; i++) {
        // printf("  free buffer[%d]=%p\n", i, pool->buffer[i]);
        buffer_free(pool->buffer[i]);
    }

    free(pool->buffer);
    free(pool);
}

buffer_t *buffer_pool_get(buffer_pool_t *bp) {
    if (bp == NULL)
        return NULL;
    if (bp->type == RING) {
        /* Strikter Ring: Puffer werden in fester Reihenfolge vergeben.  Ist der
           nächste noch belegt, ist der Pool voll; es wird nicht übersprungen,
           damit die Vergabereihenfolge gleich der Verbrauchsreihenfolge bleibt
           (siehe buffer_pool_next_used()). */
        if ((bp->next < 0) || (bp->next >= bp->buffer_cnt))
            bp->next = 0;
        buffer_t *buffer = bp->buffer[bp->next];
        if (buffer_is_dirty(buffer))
            return NULL;
        buffer_reset(buffer);
        buffer->state = BUFFER_DIRTY;
        buffer->id = (uint8_t)bp->next;
        bp->next = (int8_t)((bp->next + 1) % bp->buffer_cnt);
        return buffer;
    }
    for (uint8_t i = 0; i < bp->buffer_cnt; i++) {
        if (!buffer_is_dirty(bp->buffer[i])) {
            buffer_t *buffer = bp->buffer[i];
            buffer_reset(buffer);
            buffer->state = BUFFER_DIRTY;
            buffer->id = i;
            return buffer;
        }
    }
    return NULL;
}

/* Liefert den ersten belegten Puffer, der im Ring nach 'after' kommt ('after'
   selbst ausgenommen), oder NULL.  Bei einem RING-Pool ist das der als nächstes
   vergebene, also der älteste noch nicht verbrauchte Puffer. */
buffer_t *buffer_pool_next_used(buffer_pool_t *bp, const buffer_t *after) {
    if ((bp == NULL) || (after == NULL) || (after->id >= bp->buffer_cnt))
        return NULL;
    for (uint8_t i = 1; i < bp->buffer_cnt; i++) {
        buffer_t *b = bp->buffer[(after->id + i) % bp->buffer_cnt];
        if (buffer_is_dirty(b))
            return b;
    }
    return NULL;
}

em_msg buffer_pool_return(buffer_pool_t *bp, buffer_t *buffer) {
    em_msg res = EM_ERR;
    if (!bp) {
        printf("bp  is NULL" NL);
        return res;
    }
    if (!buffer) {
        printf("buffer is  NULL" NL);
        return res;
    }
    /* >= statt "> cnt-1": bei buffer_cnt==0 würde cnt-1 (uint8_t) zu 255
     * unterlaufen und der OOB-Zugriff bp->buffer[buffer->id] wäre erlaubt. */
    if (buffer->id >= bp->buffer_cnt) {
        printf("buffer is  larger allowed" NL);
        return EM_ERR;
    }
    if (buffer->state == BUFFER_DIRTY) {
        printf("Buffer is dirty" NL);
        return EM_ERR;
    }
    /* Pointer prüfen (gehört der Buffer wirklich zum Pool?) */
    if (bp->buffer[buffer->id] != buffer) {
        printf("buffer id do not match" NL);
        printf("bp->buffer[buffer->id]: %p" NL, bp->buffer[buffer->id]);
        printf("buffer                : %p" NL, buffer);
        return EM_ERR;
    } else {
        return EM_OK;
    }
    return EM_OK;
}

em_msg buffer_pool_print(buffer_pool_t *bp, char *title) {
    em_msg res = EM_ERR;
    if (title)
        printf("%s" NL, title);
    if (bp == NULL) {
        printf("Buffer pool is NULL" NL);
        return res;
    }
    // printf("Buffer pool %p with %d buffers and type %d:" NL, bp, bp->buffer_cnt, bp->type);
    for (uint8_t i = 0; i < bp->buffer_cnt; i++) {
        buffer_print(bp->buffer[i], "bp");
    }
    res = EM_OK;
    return res;
}
