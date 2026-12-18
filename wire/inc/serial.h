/*
 * The MIT License (MIT)
 *
 * Copyright (c) 2018 Tobias Badertscher
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 *
 * serial_io.h
 *
 *  Created on: 12.05.2018
 *      Author: badi
 */

#ifndef INC_SERIAL_IO_H_
#define INC_SERIAL_IO_H_
#include "main.h"
#include "buffer.h"
#include "buffer_pool.h"
#include "common.h"
#include "device.h"
#include "keyboard.h"
#include "_time.h"

#define UART_TIMEOUT_MS 100
#define USB_TIMEOUT_MS  100

#ifndef TX_BUFFER_SIZE
#define TX_BUFFER_SIZE 96
#endif
#ifndef RX_BUFFER_SIZE
#define RX_BUFFER_SIZE 20
#endif
#ifndef TX_BUFFER_SIZE
#define USB_TX_BUFFER_SIZE 1024
#endif

#define DMA_TX_BUFFER_SIZE 4096

/* Rx: hat sich isio.buffer[SIO_RX] so lange nicht geändert (kein neues Zeichen),
   gilt die Eingabe auch ohne Zeilenende als vollständig und serial_scan()
   wendet sie auf isio.state an.  Im Line-Mode (serial_set_line_mode(true))
   ist dieses Timeout aus, dort zählt nur CR oder LF (ENTER). */
#ifndef SERIAL_RX_TIMEOUT_MS
#define SERIAL_RX_TIMEOUT_MS 100
#endif

typedef enum {
  SIO_ERROR = -1,
  SIO_OK = 0,
} sio_res_e;

typedef enum { SIO_RX = 0, SIO_TX, SIO_RXTX_CNT } sio_channel_e;

#define SERIAL_USE_POOL 1
#define SERIAL_USE_RING 0

typedef enum {
  RAW        = 1,
  TIMESTAMP  = 2,
  GAP_DETECT = 4,
  ONE_SHOT   = 0x8,
  USE_UART   = 0x10,
  USE_DMA_RX = 0x20,
  USE_DMA_TX = 0x40,
  USE_USB    = 0x80,
  MEASURE_BYTE_PER_SECONDS= 0x100,
} print_e;

typedef struct _sio_t {
  UART_HandleTypeDef *uart;
  buffer_t *buffer[SIO_RXTX_CNT];
  cycle_t  *cycle;
  print_e mode;
} sio_t;


typedef struct isio_s {
    UART_HandleTypeDef *uart;
    cycle_t       * cycle;
    buffer_t      * buffer[SIO_RXTX_CNT];
    print_e         mode;
    buffer_t * volatile cbuffer;     // Pool-Puffer, den die DMA gerade sendet; NULL = UART frei
#if SERIAL_USE_POOL==1
    buffer_pool_t * pool;
#endif
#if SERIAL_USE_RING==1
    buffer_t      * ring;
#endif
    bool            apply_change;
    int8_t          ready[SIO_RXTX_CNT];   // [SIO_RX]: Eingabe wurde ausgeliefert, beim nächsten Abholen verwerfen
    volatile uint32_t rx_tick;             // HAL_GetTick() der letzten Änderung von buffer[SIO_RX]
    dev_handle_t    devh;
    state_t         state;
    bool            init;
    uint32_t        ser_overflow;
    uint32_t        usb_drop_cnt;
    uint32_t        cTxBytePerSecond;
} isio_t;

uint32_t  serial_get_byte_per_second();
void      serial_reset_byte_per_second();
em_msg    serial_rx_release(dev_handle_t dev);
void      serial_reset(dev_handle_t dev);
uint32_t  serial_overfow(void);
uint32_t  serial_usb_drop();
void      serial_mode_set(print_e mode);
print_e   serial_mode_get();
int32_t   serial_waitForNumber(char **key);
void      serial_set_line_mode(bool on);   // Rx: Eingabe nur bei CR/LF fertig, kein Timeout
em_msg    serial_rx_watchdog(void);
em_msg    serial_tx_flush(uint32_t timeout_ms); // wait until the DMA TX queue is empty
uint32_t  serial_uart_printf(char *line , uint16_t len);

extern kybd_t serial_dev;
extern device_t serial_io;
extern time_handle_t  srxhdl;
extern time_handle_t  stxhdl;
extern isio_t isio;

#endif /* INC_SERIAL_IO_H_ */
