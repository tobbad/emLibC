/*
 * statistics.h
 *
 *  Created on: 06.12.2026
 *      Author: badi
 */

#ifndef EMLIBC_COMMON_INC_STATISTICS_H_
#define EMLIBC_COMMON_INC_STATISTICS_H_
// This module is based on pysical units

typedef struct statistics_s {
    bool     init;
    char *   unit;
    uint32_t cnt;    // cnt of values updated
    int64_t  sum;    // total cuurrent sum
    int64_t  lvalue; // last value
    int64_t  max;    // maximal value
    int64_t  min;    // minimal value
}statistics_t;


em_msg statistics_init(statistics_t *stat, char * unit);
em_msg statistics_update(statistics_t *stat, int64_t value);
char * statistics_str(statistics_t *stat);




#endif /* EMLIBC_COMMON_INC_STATISTICS_H_ */
