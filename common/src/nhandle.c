/*
 * nhandle.c
 *
 *  Created on: Dec 24, 2026
 *      Author: badi
 */
#include "common.h"
#include "nhandle.h"

typedef struct sinle_handle_s{
    char   name[NHANDLE_TEXT+1];
} single_nhandle_t;


typedef struct handle_s{
    bool             init;
    uint16_t         used;
    int8_t           last;
    single_nhandle_t single[NHANDLE_CNT];
} nhandles_t;

nhandles_t my_handle;


em_msg nhandle_check(nhandle_t hdl) {
     if ((hdl >= 0) && (hdl < NHANDLE_CNT)) {
        return EM_OK;
    }
    return EM_ERR;
}


em_msg   nhandle_init(){
    if (my_handle.init) return EM_OK;
    my_handle.init = true;
    my_handle.used = 0;
    my_handle.last = NHANDEL_NA;
    for (uint8_t i=0;i<NHANDLE_CNT;i++){
        memset(my_handle.single[i].name, 0, NHANDLE_TEXT);
    }
    return EM_OK;
}

nhandle_t nhandle_search(char *name){
    for (nhandle_t hdl = 0; hdl < NHANDLE_CNT; hdl++) {
            if (strcmp(name, my_handle.single[hdl].name)== 0){
                return hdl;
        }
    }
    return NHANDEL_NA;
}

nhandle_t nhandle_single_set(nhandle_t nhdl, char *name){
    if (nhandle_check(nhdl) == EM_ERR) return NHANDEL_NA;
    if ((!name) || (strlen(name)<1))   return NHANDEL_NA;
    for (uint8_t i=0;i<NHANDLE_CNT;i++)
        if (strcmp(name, my_handle.single[i].name) != 0){
            my_handle.last++;
            strcpy(my_handle.single[nhdl].name, name);
        }
    return my_handle.last;
}

nhandle_t nhandle_new(char *name){
    // clang-format off
    if (!name) return -1;
    // clang-format on
    uint8_t len = strlen((char *)name);
    /* name-Feld ist LINE_CHAR gross -- nicht darüber hinaus kopieren. */
    len = MIN(len, (uint8_t)(NHANDLE_TEXT - 1));
    if (strlen(name) == 0) return NHANDEL_NA;
    nhandle_t nhdl = nhandle_search(name);
    if (nhdl !=NHANDEL_NA) return nhdl;
    for (nhandle_t hdl = 0; hdl < NHANDLE_CNT; hdl++) {
        if ((my_handle.used & (1 << hdl)) == 0) {
            my_handle.used |= (1 << hdl);
            return nhandle_single_set(hdl, name);
        }
    }
    return NHANDEL_NA;
};

em_msg   nhandle_delete(nhandle_t nhdl){
    em_msg res = EM_ERR;
    if (!my_handle.init) return res;
    if (nhandle_check(nhdl) == EM_ERR) return res;
    if (my_handle.used & (1U << nhdl)){
        my_handle.used &= ~(1U << nhdl);
        res = EM_OK;
    }
    return res;
}
