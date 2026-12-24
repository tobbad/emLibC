/*
 * nhandle.h: named handle
 *
 *  Created on: 24.12.2026
 *      Author: badi
 */

#ifndef EMLIBC_COMMON_INC_NHANDLE_H_
#define EMLIBC_COMMON_INC_NHANDLE_H_

#define NHANDLE_TEXT 10
#define NHANDLE_CNT  16
#define NHANDEL_NA  -1

typedef int8_t  nhandle_t;


em_msg    nhandle_init();
nhandle_t nhandle_new(char *name);
em_msg    nhandle_delete(nhandle_t dev);


#endif /* EMLIBC_COMMON_INC_NHANDLE_H_ */
