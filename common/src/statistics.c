/*
 * statistics.c
 *
 *  Created on: 06.12.2026
 *      Author: badi
 */
#include "common.h"
#include "statistics.h"


#define  FMT_BUFFER_SIZE 42

static idx2str_t phy_unit[]={
    {.str = "ns", .idx = -9},
    {.str = "us", .idx = -6},
    {.str = "ms", .idx = -3},
    {.str = "s",  .idx =  0},
 };

static idxa2str_t phy_unit_a={
    .cnt = ELCNT(phy_unit),
    .entry= (idx2str_t*)&phy_unit
};

static char *valid_unit(char *unit){
    char *res = "tick";
    for (uint8_t i=0;i<phy_unit_a.cnt;i++){
        if (strcmp(phy_unit_a.entry[i].str, unit) == 0) return phy_unit_a.entry[i].str;
    }
    return res;
};

em_msg statistics_check(statistics_t *stat){
    // clang-format off
    em_msg res = EM_ERR;
    if (!stat)  return res;
    if (!stat->init) return res;
    // clang-format on
    res =EM_OK;
    return res;
};

em_msg statistics_init(statistics_t *stat, char * unit){
    em_msg res = EM_ERR;
    char *_unit = valid_unit(unit);
    stat->cnt  =  0;
    stat->sum  =  0;
    stat->lvalue  =  0;
    stat->unit = _unit;
    stat->min  =  INT64_MAX;
    stat->max  =  INT64_MIN;
    stat->init =  true;
    res = EM_OK;
    return res;
}

em_msg statistics_update(statistics_t *stat, int64_t value){
    em_msg res = EM_ERR;
    // clang-format on
    if (!stat)  return res;
    if (!stat->init) return res;
    // clang-format off
    stat->cnt++;
    stat->sum    += value;
    stat->lvalue  = value;
    if (value>stat->max){
        stat->max = value;
    }
    if (value<stat->min){
        stat->min = value;
    }
    res = EM_OK;
    return res;
}


char * statistics_str(statistics_t *stat){
    static char res[FMT_BUFFER_SIZE];
    if (stat->cnt==0) {
        snprintf(res,FMT_BUFFER_SIZE, "ERROR: Division by 0");
    } else {
        double mean =(double) stat->sum/stat->cnt;
        snprintf(res, FMT_BUFFER_SIZE, "%10.0f %-4s cnt=%6" PRIu32 " max=%10" PRId64,  mean, stat->unit, stat->cnt, stat->max);
    }
    return res;
}

