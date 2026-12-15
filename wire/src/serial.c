/*
 * The MIT License (MIT)
 *
 * Copyright (c) 2018 Tobias Badertscher
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to
 * deal in the Software without restriction, including without limitation the
 * rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
 * sell copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 *
 * serial_io.c
 *
 * To use this printf support you  should configure the UARt with
 * DMA support and IRQ on DMA and UART should be allowed.
 *
 *  Created on: 12.05.2018
 *      Author: badi
 */
#undef USE_USB
#include "_time.h"
#include "common.h"
#include "hal_port.h"
#include "main.h"
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef HAL_PCD_MODULE_ENABLED
#ifdef USE_TINY_USB
#include "tinyUSB.h"
#include "tusb.h"
#endif
#endif

#if defined(STM32F303xC)
#include "stm32f3xx.h"
#elif defined(STM32F407xx) || defined(STM32F401xE)
#include "stm32f4xx.h"
#elif defined(STM32H755xx) || defined(STM32H743xx)
#include "stm32h7xx.h"
#elif defined(STM32L476xx) || defined(STM32L432xx) || defined(STM32L412xx) || defined(STM32L475xx)
#include "stm32l4xx.h"
#elif defined(STM32L053xx)
#include "stm32l0xx.h"
#else
#error Undefined platform
#endif
#include "_time.h"
#include "common.h"
#include "hal_port.h"
#include "main.h"
#include "serial.h"
#include "state.h"

static buffer_t _tx_buffer = {.size = TX_BUFFER_SIZE, .type= RING};
// Line mode (serial_set_line_mode()): input counts as complete only at CR or LF,
// the SERIAL_RX_TIMEOUT_MS idle timeout is off (boot prompts, typed by hand).
static volatile bool line_mode = false;
// serial_apply_change() (UART RX interrupt) stashes here instead of
// printf'ing directly; serial_scan() (main loop) prints and clears it.
static volatile bool   key_applied_pending    = false;
static volatile int8_t key_applied_res        = 0;
static volatile em_msg key_applied_propagate  = EM_ERR;
static volatile int8_t key_applied_value      = 0;
buffer_t *tx_buffer;
static char serBuf[TX_BUFFER_SIZE];

#define POOL_SIZE 90
// Höchstwartezeit in serial_mode_set() beim Umschalten DMA -> blockierend
// (volle Warteschlange: 90 Zeilen à ~8 ms bei 115200 Baud).
#define SERIAL_TX_FLUSH_MS 1000

time_handle_t srxhdl;
time_handle_t stxhdl;
isio_t isio;
static void serial_apply_change(uint8_t *mem);
#if SERIAL_USE_POOL==1
static void      serial_release_tx(buffer_pool_t *pool, buffer_t *b);
static buffer_t *serial_dma_tx_start(UART_HandleTypeDef *uart, buffer_pool_t *pool, buffer_t *b,
                                     uint32_t *overflow, time_handle_t thdl, cycle_t *cycle);
static buffer_t *serial_tx_done(UART_HandleTypeDef *uart, buffer_pool_t *pool, buffer_t *done,
                                uint32_t *overflow, time_handle_t thdl, cycle_t *cycle);
#endif
em_msg serial_rx_watchdog(void);
static em_msg serial_rx_restart(bool discard);
static int16_t serial_rx_line(void);

em_msg serial_init(dev_handle_t devh, dev_type_e dev_type, void *dev) {
    if (isio.init)
        return EM_ERR;
    if (dev == NULL)
        return EM_ERR;
    sio_t *init = dev;
    if (init->uart == NULL)
        return EM_ERR;
    memset(&isio, 0, sizeof(isio_t));
    isio.uart  = init->uart;
    isio.cycle = init->cycle;
    isio.mode  = init->mode;
    isio.devh  = dev_type;
    isio.buffer[SIO_RX] = buffer_new_buffer_t(init->buffer[SIO_RX]);
    isio.buffer[SIO_TX] = buffer_new_buffer_t(init->buffer[SIO_TX]);
    state_init(&isio.state);
#if SERIAL_USE_POOL==1
    isio.pool = buffer_pool_new(POOL_SIZE, TX_BUFFER_SIZE, LINEAR, RING);
    if (isio.pool == NULL) {
        isio.mode &= ~USE_DMA_TX;
        isio.mode |= USE_UART;      /* fall back to polled output */
    }
#endif
#if SERIAL_USE_RING==1
    isio.ring = buffer_new(ENTRY_CNT * TX_BUFFER_SIZE, RING);
#endif
    isio.ser_overflow = 0;
    isio.usb_drop_cnt = 0;
    isio.cTxBytePerSecond = 0;
    tx_buffer = buffer_new_buffer_t(&_tx_buffer);
    isio.init = true;
    serial_mode_set(isio.mode | USE_DMA_RX);
    srxhdl = time_new("srxhdl");
    stxhdl = time_new("stxhdl");
    time_set_mode(stxhdl, (serial_mode_get() & ONE_SHOT) ? ONESHOT : 0);
    return  serial_rx_restart(true);
}


/* Main loop: the input in isio.buffer[SIO_RX] has been processed - clear it
   and restart the reception at mem[0] right away, so the gap in which a key
   could be missed is as short as possible. */
em_msg serial_rx_release(dev_handle_t dev){
    em_msg res = EM_ERR;
    if (!isio.init)
        return res;

    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (isio.uart->RxState != HAL_UART_STATE_READY) {
        HAL_UART_AbortReceive(isio.uart);   // DMA must not write while clearing
    }
    buffer_t *p = buffer_reset(isio.buffer[SIO_RX]);
    if (p!=NULL){
        res = EM_OK;
    }

    isio.ready[SIO_RX] = false;
    serial_rx_restart(false);
    __set_PRIMASK(primask);
    return res;
}

print_e serial_mode_get() {
    if (!isio.init)
        return EM_ERR;
    return isio.mode;
};

void serial_mode_set(print_e mode) {
    if (!isio.init)
        return;
#if SERIAL_USE_POOL==1
    if ((mode & USE_DMA_TX) && (isio.pool == NULL)) {
        // Kein Pool (Allokation in serial_init() fehlgeschlagen): wie dort
        // blockierend senden, sonst ginge jede Ausgabe als ser_overflow verloren.
        mode &= ~USE_DMA_TX;
        mode |= USE_UART;
    }
    if ((isio.mode & USE_DMA_TX) && !(mode & USE_DMA_TX)) {
        // DMA -> blockierend: erst die Warteschlange leeren, sonst liefert
        // HAL_UART_Transmit() HAL_BUSY, solange noch Pool-Puffer gesendet werden.
        serial_tx_flush(SERIAL_TX_FLUSH_MS);
    }
#else
    mode &= ~USE_DMA_TX;            // ohne Pool gibt es kein DMA-Senden
#endif
    isio.mode = mode;
}

uint32_t serial_get_byte_per_second() {
    uint32_t ret = isio.cTxBytePerSecond;
    ret = isio.cTxBytePerSecond = 0;
    return ret;
};

/* Newlib stdin hook.  printf() already links the stdio streams and with them
   _read (__sread -> _read_r -> _read), so a _read must exist.  Without this
   one, the weak _read in Core/Src/syscalls.c is used, which calls the
   undefined __io_getchar() and would crash on getchar()/scanf().

   Console input does NOT come in through stdin.  It arrives like this:

   UART  HAL_UARTEx_ReceiveToIdle_DMA() writes directly into
         isio.buffer[SIO_RX]->mem (appending at mem[used], line endings
         included).  HAL_UARTEx_RxEventCallback() (interrupt) adds the new
         bytes to used and marks the buffer BUFFER_FREE at CR or LF.
         serial_rx_line() (main loop, called by serial_scan() and
         serial_waitForNumber()) also completes an input after
         SERIAL_RX_TIMEOUT_MS without a change (not in line mode), removes
         the line endings and lower-cases it.

   USB   tud_cdc_rx_cb() (Core/Src/tinyUSB.c, in tud_task()) collects into
         urx_buffer.  serial_scan() applies it and copies it with
         buffer_transfer() into isio.buffer[SIO_RX]; serial_waitForNumber()
         reads urx_buffer.mem directly.

   Both end up in isio.buffer[SIO_RX] (rxb in main.c), which main.c reads
   after keyboard_scan(rb_system.sDev).  So stdin always reports "no data". */
int _read(int file, char *ptr, int len) {
    (void)file;
    (void)ptr;
    (void)len;
    return 0;
}

buffer_t *serial_formatOut(uint8_t *ptr, int32_t txLen) {
    int16_t len = 0;

    static uint8_t gap_idx = 0;
    uint32_t tick = 0;
    memset(serBuf, 0 , TX_BUFFER_SIZE);
    // tx_buffer ist ein Zwischenpuffer pro Aufruf.  Wurde die letzte Zeile nicht
    // weitergereicht (z.B. Pool voll), steckt sie sonst noch darin: buffer_set()
    // lehnt die neue Zeile dann ab und die alte würde erneut gesendet.
    buffer_reset(tx_buffer);
    if (isio.mode & TIMESTAMP) {
        tick = HAL_GetTick();
        len = sprintf((char *)serBuf, "%010ld: ", tick);
    }
    if (isio.mode & GAP_DETECT) {
        len += sprintf((char *)&serBuf[len], " %x ", gap_idx);
        gap_idx = (gap_idx + 1) % USE_DMA_TX;
    }
    // clang-format off
    int32_t room = TX_BUFFER_SIZE - len;          // Platz nach Zeitstempel
    if (txLen <= room) {
        memcpy(&serBuf[len], ptr, (size_t)txLen);
        len += (int16_t)txLen;
    } else {                                      // kürzen, Zeile bleibt eine Zeile
        int32_t copy = room - (int32_t)TRUCT_NL_LEN;
        if (copy < 0) copy = 0;
        memcpy(&serBuf[len], ptr, (size_t)copy);
        len += (int16_t)copy;
        memcpy(&serBuf[len], TRUNCT_NL, TRUCT_NL_LEN);
        len += (int16_t)TRUCT_NL_LEN;
        isio.ser_overflow++;
    }
    buffer_set(tx_buffer, (uint8_t *)serBuf, len); // immer, auch gekürzt
    return tx_buffer;
}

int _write(int32_t file, uint8_t *ptr, int32_t txLen) {
    // clang-format off
    if (!isio.init) return EM_ERR;
    if (!ptr) return EM_ERR;
    // clang-format on
    if (in_interrupt()) {
        // Save ptr, len
        return 0;
    }
    buffer_t *out = serial_formatOut(ptr, txLen);
    // Nichts zu senden: sonst lehnt HAL_UART_Transmit_DMA() Size 0 mit
    // HAL_ERROR ab und das würde fälschlich als ser_overflow gezählt.
    if (out->used == 0) {
        return txLen;
    }
    if (isio.mode & USE_USB) {
#ifdef HAL_PCD_MODULE_ENABLED
#ifdef USE_TINY_USB
        time_start(utxhdl, out->used, out->mem, isio.cycle);
        // tud_cdc_connected() alone can't tell "no USB cable at all" apart
        // from "cable enumerated, but no terminal has opened the port" (same
        // DTR-gated false either way -- see main.c's enumeration wait for the
        // same distinction). Gate the drop count on tud_mounted() instead: no
        // cable means nothing was ever offered to drop, so it doesn't count;
        // mounted-but-not-connected is a real USB link nobody is reading, so
        // it still counts, same as a mid-transfer timeout below.
        bool mounted = tud_mounted();
        bool con = tud_cdc_connected();
        if (con) {
            static bool first = false;
            char fist_str[] = "IS_USB"NL;
            if (!first){
                tud_cdc_write(fist_str, 8);
                first = true;
            }
            // tud_cdc_write() queues into a CFG_TUD_CDC_TX_BUFSIZE (64 B, full
            // speed) ring buffer and can accept less than requested once it is
            // full — a single formatted line (up to TX_BUFFER_SIZE=96 B) can
            // already exceed that.  Flush and let tud_task() drain the FIFO to
            // the wire, then retry the remainder, bounded so a host that stops
            // reading cannot block this call forever.
            uint32_t sent = 0;
            uint32_t deadline = HAL_GetTick() + USB_TIMEOUT_MS;
            while (sent < (uint32_t)out->used && con && HAL_GetTick() < deadline) {
                sent += tud_cdc_write(out->mem + sent, (uint32_t)out->used - sent);
                tud_cdc_write_flush();
                con = tud_cdc_connected();
            }
            if (sent != (uint32_t)out->used) {
                isio.usb_drop_cnt += (uint32_t)out->used - sent;
            }
        } else if (mounted) {
            isio.usb_drop_cnt += out->used;
        }
        // !mounted: no USB cable at all -- nothing was offered, so nothing
        // was dropped. Previously this branch fired on every !con, which
        // made usb_drop_cnt grow by the full console byte volume on any
        // board that only ever runs over its UART bridge (never plugged
        // into a USB host) -- thousands per "s" query, tracking console
        // volume instead of real USB failures.
        // utxhdl: Zeit, die printf im USB-Zweig verbringt (Start oben, gleicher Aufruf)
        time_stop(utxhdl, NULL);

#endif
#endif
    }
    if (isio.uart != NULL) {
        if (isio.mode & (USE_UART)) {
            if (isio.mode & USE_DMA_TX) {
#if SERIAL_USE_POOL==1
                /* Holen, füllen und ggf. starten atomar zur TxCplt-ISR: diese
                   sendet jeden belegten Pool-Puffer, also darf sie keinen
                   halb gefüllten sehen (memcpy von max. TX_BUFFER_SIZE Byte). */
                uint32_t primask = __get_PRIMASK();
                __disable_irq();
                buffer_t *buffer = buffer_pool_get(isio.pool);
                if (buffer == NULL) {                       // alle Puffer belegt
                    isio.ser_overflow++;
                } else if (buffer_transfer(out, buffer) == EM_ERR) {
                    serial_release_tx(isio.pool, buffer);   // nie gesendet: direkt zurück
                    isio.ser_overflow++;
                } else if (isio.cbuffer == NULL) {        // UART frei: selbst starten
                    isio.cbuffer = serial_dma_tx_start(isio.uart, isio.pool, buffer,
                                                       &isio.ser_overflow, stxhdl, isio.cycle);
                }                                           // sonst startet ihn die TxCplt-ISR
                __set_PRIMASK(primask);
#else
                isio.ser_overflow++;
#endif
                return txLen;
            } else{
                if ((buffer_transfer(out, isio.buffer[SIO_TX]) == EM_ERR)) {
                    isio.ser_overflow++;
                    return txLen;
                }
                time_start(stxhdl, isio.buffer[SIO_TX]->used, isio.buffer[SIO_TX]->mem, isio.cycle);
                // HAL_BUSY: eine DMA-Übertragung läuft noch (Modus eben umgeschaltet
                // und serial_tx_flush() lief ab) - die Zeile ist verloren, mitzählen.
                if (HAL_UART_Transmit(isio.uart, isio.buffer[SIO_TX]->mem, isio.buffer[SIO_TX]->used,
                                      UART_TIMEOUT_MS) != HAL_OK) {
                    isio.ser_overflow++;
                }
                time_stop(stxhdl, NULL);
                isio.ready[SIO_TX] = true;
                return txLen;
            }
            // does not work, needs a too large buffer
        }
    } else {
        printf("No UART or USB is given" NL);
    }
    return txLen;
}

static em_msg serial_io_open(dev_handle_t devh, void *dev) {
    if (!isio.init)
        return EM_ERR;
    return serial_init(0, 0, dev);
}

static em_msg serial_read(dev_handle_t hdl, uint8_t *buffer, int16_t *cnt) {
    if (!isio.init)
        return EM_ERR;
    if ((buffer == NULL) || (cnt == NULL))
        return EM_ERR;
    if (*cnt < 0)
        return EM_ERR;
    em_msg res = EM_OK;
    int16_t _cnt = MIN(*cnt, isio.buffer[SIO_RX]->used);
    buffer = memcpy(buffer, isio.buffer[SIO_RX]->mem, _cnt);
    *cnt = _cnt;
    return res;
}

static em_msg serial_write(dev_handle_t hdl, const uint8_t *buffer, int16_t cnt) {
    // clang-format off
    if (!isio.init) return EM_ERR;
    // clang-format on
    printf("%s", buffer);
    return EM_OK;
}

device_t serial_io = {
    .open = &serial_io_open,
    .read = &serial_read,
    .write = &serial_write,
    .ioctrl = NULL,
    .close = NULL,
    .ready_cb = NULL,
    .dev_type = DEV_OPEN | DEV_READ | DEV_WRITE,
};

// If the result >0: number of char in buffers
// EM_ERR: Serial was not initialized
// 0: no complete input yet
//
// The UART DMA writes straight into isio.buffer[SIO_RX]->mem, line endings
// included.  An input is complete once a CR or LF arrived (the Rx event callback
// marks the buffer BUFFER_FREE) or - outside line mode - once the buffer has
// not changed for SERIAL_RX_TIMEOUT_MS.  Only then is it applied to
// isio.state, here in the main loop and not in the UART interrupt: printf
// ends in a blocking HAL_UART_Transmit/USB write, and in_interrupt()
// (common.c) is a stub that always returns false.
// The input handed out stays in isio.buffer[SIO_RX]->mem (line endings
// stripped) until the next call, which discards it (serial_rx_line()).
static int16_t serial_scan(dev_handle_t dev) {
    if (!isio.init)
        return EM_ERR;
#ifdef HAL_PCD_MODULE_ENABLED
    // USB CDC: tud_cdc_rx_cb() (Core/Src/tinyUSB.c) collects into urx_buffer;
    // take it over into the Rx buffer that main.c reads (rxb).
    if (urx_buffer.state == BUFFER_DIRTY) {
        serial_apply_change(urx_buffer.mem);
        buffer_transfer(&urx_buffer, isio.buffer[SIO_RX]);
        time_stop(urxhdl, NULL);
        return isio.buffer[SIO_RX]->used;
    }
    if ((isio.buffer[SIO_RX]->state == BUFFER_DIRTY) ) {
        serial_apply_change(isio.buffer[SIO_RX]->mem);
        time_stop(srxhdl, NULL);
        return isio.buffer[SIO_RX]->used;
    }
#endif
    if (serial_rx_line() == 0) {
        return 0;
    }
    serial_apply_change(isio.buffer[SIO_RX]->mem);
    if (state_get_dirty(&isio.state)) {
        printf("Apply Key = %s"NL, isio.buffer[SIO_RX]->mem);
    }
    return isio.buffer[SIO_RX]->used;
};

void serial_reset(dev_handle_t dev) {
    // Reception first: the DMA must not keep writing into the buffer
    // while it is cleared.
    if (isio.uart != NULL) {
        HAL_UART_AbortReceive(isio.uart);
    }
    buffer_reset(isio.buffer[SIO_RX]);
    isio.ready[SIO_RX] = false;
    buffer_reset(isio.buffer[SIO_TX]);
    state_reset(&isio.state);
#ifdef HAL_PCD_MODULE_ENABLED
    buffer_clear(&urx_buffer);
#endif
    serial_rx_restart(true);
    return;
};

uint32_t serial_overfow(){
    if (!isio.init)
        return EM_ERR;
    uint32_t overflow  = isio.ser_overflow;
    isio.ser_overflow = 0;
    return overflow;
}


uint32_t  serial_usb_drop(){
    if (!isio.init)
        return EM_ERR;
    uint32_t dropCnt  = isio.usb_drop_cnt;
    isio.usb_drop_cnt = 0;
    return dropCnt;
}

static void serial_set_state(dev_handle_t dev, const state_t *state) { state_set_state(state, &isio.state); };

static void serial_get_state(dev_handle_t dev, state_t *ret) {
    if (!isio.init)
        return;
    if (ret == NULL)
        return;
    isio.state.first = ret->first;
    isio.state.cnt = ret->cnt;
    memcpy(ret, &isio.state, sizeof(state_t));
};

static void serial_apply_change(uint8_t *mem) {
    if (!isio.init)
        return;
    uint16_t len = strlen((char*)mem);
    if (len > 0) {
        int8_t res = cuint82int(mem);
        if (res >= 0) {
            if (!state_get_dirty(&isio.state)) {
                em_msg pres = state_propagate_by_idx(&isio.state, res);
                if (pres == EM_ERR){
                    printf("Invalid propagate on key %d"NL, res);
                }
            }
        }
    }
}

static em_msg serial_diff(dev_handle_t dev, state_t *ref, state_t *diff) {
    if (!isio.init)
        return EM_ERR;
    return state_diff(ref, &isio.state, diff);
};

static em_msg serial_add(dev_handle_t dev, state_t *add) {
    if (!isio.init)
        return EM_ERR;
    return state_add(&isio.state, add);
};

static bool serial_isdirty(dev_handle_t dev) {
    if (!isio.init)
        return EM_ERR;
    return isio.state.dirty;
};

static void serial_undirty(dev_handle_t dev) {
    if (!isio.init)
        return;
    state_set_undirty(&isio.state);
};

kybd_t serial_dev = {
    .init = &serial_init,
    .scan = &serial_scan,
    .reset = &serial_reset,
    .set_state = &serial_set_state,
    .state = &serial_get_state,
    .diff = &serial_diff,
    .add = &serial_add,
    .isdirty = &serial_isdirty,
    .undirty = &serial_undirty,
    .dev_type = TERMINAL,
    .cnt = 8,
    .first = 1,
};

int32_t serial_waitForNumber(char **key) {
    // *key always points to valid text: the received input, or "" when
    // there is none.  The boot prompts test *key for 'r' and 'd'.
    static char no_key[] = "";
    if (key != NULL)
        *key = no_key;
    if (!isio.init)
        return EM_ERR;
    char* endptr;
#ifdef HAL_PCD_MODULE_ENABLED
    if (urx_buffer.state == BUFFER_DIRTY) {
        if (key != NULL)
            *key = (char *)&urx_buffer.mem[0];
        return cuint82int(&urx_buffer.mem[0]);
    }
#endif
    // serial_rx_line() first discards the input handed out by the previous
    // call (*key pointed into it), so an invalid entry is not parsed again on
    // every poll.  It also restarts a reception ended by an Rx error - the
    // boot prompts run before the main loop.
    if (serial_rx_line() == 0) {
        return -1;
    }
    char *rx = (char *)isio.buffer[SIO_RX]->mem;
    if (key != NULL)
        *key = rx;
    errno = 0;
    long num = strtol(rx, &endptr, 10);
    // No digits ("r", "del", ...) is a command, not the number 0.
    if ((endptr == rx) || (errno == ERANGE)) {
        return -1;
    }
    return (int32_t)num;
}

#if SERIAL_USE_POOL==1
/* Gibt Pool-Puffer b frei: Felder zurücksetzen, zuletzt BUFFER_FREE setzen
   (ab dann darf buffer_pool_get() ihn neu vergeben), danach prüft
   buffer_pool_return() ihn. */
static void serial_release_tx(buffer_pool_t *pool, buffer_t *b) {
    if (b == NULL) {
        return;
    }
    b->state = BUFFER_FREE;   // ohne das bleibt b BUFFER_DIRTY und wird endlos neu gesendet
    buffer_pool_return(pool, b);
}

/* Startet die DMA-Übertragung von b.  Schlägt der Start fehl, wird b
   verworfen (*overflow++) und der nächste belegte Pool-Puffer versucht.
   Rückgabe: der Puffer, der jetzt gesendet wird, oder NULL (UART frei) -
   der Aufrufer legt ihn in isio.cbuffer ab.  Nur mit gesperrten IRQs oder
   aus der UART-ISR aufrufen. */
static buffer_t *serial_dma_tx_start(UART_HandleTypeDef *uart, buffer_pool_t *pool, buffer_t *b,
                                     uint32_t *overflow, time_handle_t thdl, cycle_t *cycle) {
    while (b != NULL) {
        time_start(thdl, b->used, b->mem, cycle);
        if (HAL_UART_Transmit_DMA(uart, b->mem, (uint16_t)b->used) == HAL_OK) {
            return b;
        }
        (*overflow)++;
        serial_release_tx(isio.pool,  b);
        b = buffer_pool_next_used(pool, b);
    }
    return NULL;
}

/* Gesendeten Puffer done freigeben und den nächsten (ältesten) belegten
   starten.  Rückgabe wie serial_dma_tx_start(). */
static buffer_t *serial_tx_done(UART_HandleTypeDef *uart, buffer_pool_t *pool, buffer_t *done,
                                uint32_t *overflow, time_handle_t thdl, cycle_t *cycle) {
    if (done == NULL) {
        return NULL;
    }
    serial_release_tx(pool, done);
    return serial_dma_tx_start(uart, pool, buffer_pool_next_used(pool, done), overflow, thdl, cycle);
}
#endif


/* Console reception
   -----------------
   The UART DMA (ReceiveToIdle) writes directly into isio.buffer[SIO_RX]->mem,
   always appending at mem[used]; line endings land there as well.  Each Rx
   event (idle line or DMA full) adds the new bytes to used and restarts the
   reception behind them, so a human typing "13" ("1" and "3" arrive in two
   events) ends up as one input.

   An input is complete (BUFFER_FREE with used > 0, reception stopped) when
     - a CR or LF was received - ENTER (Rx event callback),
     - the buffer is full (serial_rx_restart(), one byte kept for the '\0'),
     - outside line mode, the buffer has not changed for SERIAL_RX_TIMEOUT_MS
       (serial_rx_line(), main loop).
   While an input is still being collected the buffer is BUFFER_DIRTY. */

/* Line mode: only CR or LF (ENTER) completes an input, the idle timeout is off - for
   the boot prompts, where numbers are typed by hand. */
void serial_set_line_mode(bool on) {
    line_mode = on;
}

/* Main loop only (serial_scan(), serial_waitForNumber()).
   Discards the input handed out by the previous call, then returns the
   length of a new complete input in isio.buffer[SIO_RX]->mem - line endings
   removed, lower case, '\0'-terminated - or 0 if there is none yet.  The
   input stays in mem until the next call. */
static int16_t serial_rx_line(void) {
    // Normally the caller releases the input it was handed: keyboard_reset()
    // (-> serial_reset()) or buffer_reset(&rxb) in main.c.  The reception may
    // already be running again then, so it must not be stopped here.  Only
    // if the input is still in the buffer (reception paused) is it discarded
    // here - e.g. an invalid entry at a boot prompt, which would otherwise
    // block every new input.
    if (isio.ready[SIO_RX]) {
        if ((isio.buffer[SIO_RX]->state == BUFFER_FREE) && (isio.buffer[SIO_RX]->used > 0)) {
            buffer_reset(isio.buffer[SIO_RX]);
        }
        isio.ready[SIO_RX] = false;
    }
    // (Re)starts the reception if it is not running - also after an Rx error.
    serial_rx_watchdog();
    if (isio.buffer[SIO_RX]->used == 0) {
        return 0;
    }
    if (isio.buffer[SIO_RX]->state != BUFFER_FREE) {
        // No line end yet: complete only after SERIAL_RX_TIMEOUT_MS without a
        // change, and only if no byte is just arriving (DMA counter unchanged).
        if (line_mode || ((HAL_GetTick() - isio.rx_tick) < SERIAL_RX_TIMEOUT_MS)) {
            return 0;
        }
        uint32_t primask = __get_PRIMASK();
        __disable_irq();
        if ((isio.uart != NULL) && (isio.uart->RxState != HAL_UART_STATE_READY)) {
            DMA_HandleTypeDef *dma = isio.uart->hdmarx;
            if ((dma != NULL) && (__HAL_DMA_GET_COUNTER(dma) != isio.uart->RxXferSize)) {
                __set_PRIMASK(primask);
                return 0;
            }
            // The DMA must not write into the input while it is used.
            HAL_UART_AbortReceive(isio.uart);
        }
        isio.buffer[SIO_RX]->state = BUFFER_FREE;
        __set_PRIMASK(primask);
    }
    // Compact in place: every CR is dropped ("\rsd\rdd\r\n" -> "sddd"), the
    // input ends at the first LF after some text (a leading LF, e.g. left
    // over from a previous CR LF, is skipped), the rest is cleared.
    int16_t len = 0;
    for (int16_t i = 0; i < isio.buffer[SIO_RX]->used; i++) {
        uint8_t c = isio.buffer[SIO_RX]->mem[i];
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            if (len > 0) {
                break;
            }
            continue;
        }
        isio.buffer[SIO_RX]->mem[len++] = c;
    }
    memset(&isio.buffer[SIO_RX]->mem[len], 0, isio.buffer[SIO_RX]->size - len);
    isio.buffer[SIO_RX]->used = len;
    buffer_tolower(isio.buffer[SIO_RX]);
    isio.ready[SIO_RX] = true;   // discarded by the next call, empty lines too
    return len;
}
/**
 * @brief  Rx event (idle line, DMA transfer complete or half transfer) of
 *         HAL_UARTEx_ReceiveToIdle_DMA().
 * @param  huart UART handle
 * @param  size  bytes received since this reception was started at
 *               &mem[used] - not counted from mem[0]
 */
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t size) {
    if (huart != isio.uart) {
        return;
    }
    // Half transfer: the reception goes on, size is counted from its start -
    // the bytes are taken over with the following idle/complete event.
    if (HAL_UARTEx_GetRxEventType(huart) == HAL_UART_RXEVENT_HT) {
        return;
    }
    // Room the reception was started with (serial_rx_restart(): one byte is
    // kept for the '\0').  size can never exceed it, the MIN only guards
    // against a buffer changed behind the DMA's back.
    int16_t room = (int16_t)(isio.buffer[SIO_RX]->size - 1 - isio.buffer[SIO_RX]->used);
    if (room < 0) {
        room = 0;
    }
    isio.buffer[SIO_RX]->used += (int16_t)MIN((int16_t)size, room);
    isio.buffer[SIO_RX]->mem[isio.buffer[SIO_RX]->used] = '\0';
    isio.rx_tick = HAL_GetTick();
    isio.buffer[SIO_RX]->state = BUFFER_DIRTY;
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *UartHandle) {
    if (UartHandle != isio.uart) {
        return;
    }
    time_stop(stxhdl, NULL);
#if SERIAL_USE_POOL==1
    // gState ist hier schon READY
    isio.cbuffer = serial_tx_done(UartHandle, isio.pool, isio.cbuffer,
                                  &isio.ser_overflow, stxhdl, isio.cycle);
#endif
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *UartHandle) {
    if (UartHandle != isio.uart) {
        return;
    }
    /* Tx error: HAL aborted the Tx DMA and set gState READY - drop that buffer
       and go on with the next one.  This callback also fires for Rx errors
       (ORE, FE, NE) while a Tx DMA is legitimately in progress (gState still
       BUSY_TX): leave the transmission alone then. */
#if SERIAL_USE_POOL==1
    if ((isio.cbuffer != NULL) && (UartHandle->gState == HAL_UART_STATE_READY)) {
        isio.cbuffer = serial_tx_done(UartHandle, isio.pool, isio.cbuffer,
                                      &isio.ser_overflow, stxhdl, isio.cycle);
    }
#endif
    /* An Rx error (overrun ORE, framing FE, noise NE) during DMA reception is
       a "blocking" error for HAL: it aborts the reception, sets RxState to
       READY and calls this callback once the DMA abort is done - but never
       restarts the reception.  The console then stays deaf until the next
       reset, and a reset command can no longer arrive either: boards that
       still print normally but ignore every key and every "r"/"s" (USART2
       CR3.DMAR=0, ISR.ORE=1).  RxState BUSY_RX instead means a non-blocking
       error (interrupt mode only) or a Tx-side error: the reception is still
       running and must be left alone. */
    if (UartHandle->RxState == HAL_UART_STATE_READY) {
        return;
    }
    return ;
}
/* (Re)start the console reception at mem[0]: DMA until the line goes idle.
   Only while the buffer is empty - an input stays untouched until the main
   loop has fetched it and released the buffer (serial_rx_release()).
   Error flags are cleared first - a pending ORE would abort the new
   reception at once.  If the start fails, RxState stays READY and
   serial_rx_watchdog() retries. */
static em_msg serial_rx_restart(bool discard) {
    if ((isio.uart == NULL) || (isio.buffer[SIO_RX] == NULL)) {
        return EM_ERR;
    }
    // Already running, or an input waits to be fetched: nothing to do.
    if ((isio.uart->RxState != HAL_UART_STATE_READY) || (isio.buffer[SIO_RX]->used > 0)) {
        return EM_OK;
    }
    __HAL_UART_CLEAR_FLAG(isio.uart, UART_CLEAR_OREF | UART_CLEAR_FEF | UART_CLEAR_NEF | UART_CLEAR_PEF);
    if (discard){
        // Deliberate reset: drop a byte that arrived while reception was stopped.
        __HAL_UART_SEND_REQ(isio.uart, UART_RXDATA_FLUSH_REQUEST);   // RQR.RXFRQ: RXNE löschen, RDR verwerfen
    }
    if (HAL_UARTEx_ReceiveToIdle_DMA(isio.uart, isio.buffer[SIO_RX]->mem, (uint16_t)(isio.buffer[SIO_RX]->size - 1)) != HAL_OK) {
        return EM_ERR;
    }
    return EM_OK;
}

/* Wartet, bis die DMA-Sende-Warteschlange leer und das letzte Byte gesendet ist
   (isio.cbuffer == NULL), höchstens timeout_ms.  Nur aus dem Hauptprogramm mit
   freigegebenen Interrupts: sonst laufen weder TxCplt-ISR noch HAL_GetTick().
   Rückgabe: EM_OK wenn leer, EM_ERR bei Timeout oder falschem Kontext. */
em_msg serial_tx_flush(uint32_t timeout_ms) {
    if (!isio.init) {
        return EM_ERR;
    }
    if (in_interrupt() || (__get_PRIMASK() != 0U)) {
        return EM_ERR;
    }
    uint32_t start = HAL_GetTick();
    while (isio.cbuffer != NULL) {
        if ((HAL_GetTick() - start) >= timeout_ms) {
            return EM_ERR;
        }
    }
    return EM_OK;
}

/* Call from the main loop.  Restarts the console reception whenever it is not
   running - after a failed restart in an interrupt, or any other way it may
   have ended silently.  Without a running reception the board ignores every
   key and every command, including the reset that would cure it. */
em_msg serial_rx_watchdog(void) {
    em_msg res = EM_ERR;
    if (!isio.init || isio.uart == NULL) {
        return res;
    }
    // Same state the UART interrupt changes: check and restart atomically.
    // serial_rx_restart() does nothing while a complete input waits.
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    res = EM_OK;
    if (isio.uart->RxState == HAL_UART_STATE_READY) {
        serial_rx_restart(false);
    }
    __set_PRIMASK(primask);

    return res;
}
