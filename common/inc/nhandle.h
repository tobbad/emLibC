/*
 * nhandle.h: named handle
 *
 *  Created on: 24.12.2026
 *      Author: badi
 */

#ifndef EMLIBC_COMMON_INC_NHANDLE_H_
#define EMLIBC_COMMON_INC_NHANDLE_H_
#include "_time.h"
#define NHANDLE_TEXT TIME_MEAS_CHAR_PER_LINE
#define NHANDLE_CNT  TIME_MEAS_CNT
#define NHANDEL_NA  -1

typedef int8_t  nhandle_t;


em_msg    nhandle_init();
nhandle_t nhandle_new(char *name); // Return value is last+1 of the single_nhandle_t with this name
em_msg    nhandle_delete(nhandle_t dev);


#endif /* EMLIBC_COMMON_INC_NHANDLE_H_ */
