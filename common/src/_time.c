/*
 * _time.c
 *
 *  Created on: Jan 22, 2025
 *      Author: badi
 */
#include "_time.h"
#include "common.h"
#include "cycle.h"
#include "serial.h"
#include <inttypes.h>
#include "statistics.h"
#define LINE_CHAR 10
/* Cortex-M0/M0+ (ARMv6-M, z.B. STM32L0) haben keinen DWT->CYCCNT.
 * Dort wird die Zeit aus HAL-Tick (ms) + SysTick->VAL (Sub-ms) gebildet. */
#if defined(__CORTEX_M) && (__CORTEX_M < 3U)
#define TIME_USE_SYSTICK
#define NOW time_systick_ns()
#else
// Ganzzahlig: (CYCCNT * float) loeste bei grossen Zaehlerstaenden nur ~4 us auf
#define NOW ((int64_t)(((uint64_t)DWT->CYCCNT * 1000000000ULL) / _time.clk_Hz))
#endif

#define TIME_MEASURE_STR "timehdl"

typedef struct time_meas_s {
    uint32_t     tick_start;
    uint32_t     tick_stop;
    int64_t      start_ns;
    int64_t      duration_ns;
    statistics_t sduration;
    int64_t      max_duration_ns;
    int64_t     _duration_ns;     // Storage for acculumated duration data in pause
    uint32_t     tick_duration;
    statistics_t stick_duration;
    uint32_t     max_tick_duration;
    uint32_t    _tick_duration;   // Storage for acculumated duration data in pause
    uint32_t     count;
    int64_t      baud;
    char line[TIME_MEAS_CHAR_PER_LINE + 1];
} time_meas_t;

typedef struct time_single_s {
    time_meas_t measurement[TIME_MEAS_CNT];
    int8_t   idx;
    uint8_t  max;
    int64_t  init_ns;
    int64_t  last_start_ns;
    int64_t  first_ns;
    int64_t  maxBaud_ns; // This is set, when maximal baudrate was achived
    float    max_baud;
    int32_t  bytes_cnt;
    mode_e   mode;
    bool     isTimeMeasure;
    char     name[LINE_CHAR+1];
    bool     running; // time_start() ohne time_stop()
} time_single_t;


typedef struct timem_s {
    time_single_t time[TIME_DEV_CNT];
    /* Ein Bit je Handle. Muss mindestens TIME_DEV_CNT Bits fassen, sonst
       laufen die oberen Slots ins Leere: (1 << hdl) wird beim Zurueckschreiben
       abgeschnitten, der Slot gilt nie als belegt und wird mehrfach vergeben. */
    uint16_t used;
    uint32_t clk_Hz;
    float ccnt2ns;
    int64_t init_ns;
    bool init;
    bool doLoop; // becomes true when one cyle of times are stored and oneShot is active
} timem_t;

timem_t _time;

#ifdef TIME_USE_SYSTICK
static int64_t time_systick_ns(void) {
    uint32_t t0, t1, val;
    /* Tick und VAL sind nicht atomar lesbar: wiederholen, falls dazwischen
       ein SysTick-Ueberlauf (HAL_IncTick) stattgefunden hat. */
    do {
        t0 = HAL_GetTick();
        val = SysTick->VAL;
        t1 = HAL_GetTick();
    } while (t0 != t1);
    return (int64_t)t0 * 1000000 + (int64_t)((SysTick->LOAD - val) * _time.ccnt2ns);
}
#endif

em_msg time_check_hdl(time_handle_t hdl) {
    /* hdl indiziert _time.time[] (Größe TIME_DEV_CNT) -- strikt begrenzen.
     * (Frühere bitCnt==1-Klausel ließ Einzelbit-Handles >= TIME_DEV_CNT durch
     *  -> OOB auf hTime->) */
    if ((hdl >= 0) && (hdl < TIME_DEV_CNT)) {
        return EM_OK;
    }
    return EM_ERR;
}

em_msg time_check_idx(time_sidx_t idx) {
    if ((idx >= 0) && (idx  < TIME_MEAS_CNT)) {
        return EM_OK;
    }
    return EM_ERR;
}
em_msg time_search_start_str(time_handle_t hdl, char *str) {
    em_msg res = EM_ERR;
    if ((!str) || (strlen(str)<1)) return res;
    for (uint8_t idx=0;idx<TIME_MEAS_CNT;idx++){
        time_single_t *hTime = &_time.time[hdl];
        time_meas_t * iTime = &hTime->measurement[idx];
        if (strcmp(iTime->line, str)){
            return idx;
        }
    }
    return res;
}

void time_init() {
#ifndef TIME_USE_SYSTICK
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
#endif
    memset(&_time, 0, sizeof(timem_t));
    _time.init = true;
    for (uint8_t hdl = 0; hdl < TIME_DEV_CNT; hdl++) {
        time_reset(hdl);
    }
    _time.clk_Hz = HAL_RCC_GetHCLKFreq();
#ifdef TIME_USE_SYSTICK
    /* CLKSOURCE=0: SysTick laeuft mit HCLK/8 */
    if ((SysTick->CTRL & SysTick_CTRL_CLKSOURCE_Msk) == 0) {
        _time.clk_Hz /= 8;
    }
#endif
    float div = _time.clk_Hz;
    _time.ccnt2ns = 1000000000 / div;
    _time.doLoop = true;
    _time.init_ns = NOW;
}

time_handle_t time_new(char *name) {
    // clang-format off
    if (!name) return EM_ERR;
    if (!_time.init) return EM_ERR;
    // clang-format on
    uint8_t len = strlen((char *)name);
    /* name-Feld ist LINE_CHAR+1 gross -- nicht darüber hinaus kopieren. */
    len = MIN(len, (uint8_t)(LINE_CHAR ));
    for (uint8_t hdl = 0; hdl < TIME_DEV_CNT; hdl++) {
        if ((_time.used & (1 << hdl)) == 0) {
            _time.used |= (1 << hdl);
            time_single_t * hTime = &_time.time[hdl];
            memcpy(hTime->name, name, len);
            int resStringCmp = strcmp(name, TIME_MEASURE_STR);
            hTime->isTimeMeasure = (resStringCmp==0);
            hTime->init_ns = NOW;
            return hdl;
        }
    }
    printf("*** No more timing handles ***" NL);
    return -1;
}

void time_delete(time_handle_t hdl) {
    // clang-format off
    if (!_time.init) return;
    // clang-format on
    if (time_check_hdl(hdl) == EM_OK){
        time_single_t *hTime = &_time.time[hdl];
        printf("Delete handler %s (%d)" NL, hTime->name, hdl);
        _time.used &= ~(1U << hdl); /* Bit des Handles loeschen, nicht die Nummer XORen */
    } else {
        printf("*** Cannot delete handler (%d)" NL, hdl);
    }
};

em_msg time_set_mode(time_handle_t hdl, mode_e mode) {
    em_msg res = EM_ERR;
    // clang-format on
    if (time_check_hdl(hdl) == EM_ERR) return res;
    if (!_time.init) return res;
    // clang-format off
    res = EM_OK;
    time_single_t* hTime = &_time.time[hdl];
    hTime->mode = mode;
    return res;
}

mode_e time_get_mode(time_handle_t hdl) {
    // clang-format off
    if (time_check_hdl(hdl) == EM_ERR) return EM_ERR;
    if (!_time.init) return EM_ERR;
    // clang-format on
    time_single_t *hTime = &_time.time[hdl];
    return hTime->mode;
}

int8_t time_get_max(time_handle_t hdl) {
    em_msg res = EM_ERR;
    if (time_check_hdl(hdl) == EM_ERR)
        return res;

    time_single_t * hTime = &_time.time[hdl];
    return hTime->max;
}

em_msg time_set_max(time_handle_t hdl, int8_t max) {
    em_msg res = EM_ERR;
    // clang-format off
    if (!_time.init) return res;
    if (time_check_hdl(hdl) == EM_ERR) return res;
    // clang-format on
    if ((max < TIME_MEAS_CNT - 1) && (max >= 0)) {
        time_single_t *hTime = &_time.time[hdl];
        hTime->max = max;
        res = EM_OK;
    }
    return res;
}

void time_reset(time_handle_t hdl) {
    // clang-format off
    if (!_time.init) return;
    if (time_check_hdl(hdl) == EM_ERR) return;
    // clang-format on
    time_single_t *hTime = &_time.time[hdl];
    memset(&hTime->measurement, 0, sizeof(time_single_t));
    for (uint8_t i=0;i<TIME_MEAS_CNT;i++){
        time_meas_t * iTime = &hTime->measurement[i];
        statistics_init(&iTime->sduration, "ns");
        statistics_init(&iTime->stick_duration, "");
    }
    hTime->init_ns = NOW;
    hTime->first_ns = -1;
    hTime->maxBaud_ns = -1;
}

time_sidx_t time_start(time_handle_t hdl, uint8_t count, uint8_t *ptr, cycle_t *cycle) {
    // clang-format off
    if (!_time.init) return TIME_SUBIDX_ERR;
    if (time_check_hdl(hdl) == EM_ERR) return TIME_SUBIDX_ERR;
    // clang-format on
    time_single_t * hTime = &_time.time[hdl];
    if (hTime->first_ns < 0) {
        hTime->first_ns = NOW;
    }

    int8_t idx = hTime->idx;
    int8_t nIdx = time_search_start_str(hdl, (char*) ptr);
#if TIME_START_STR_RULES==1
    if (time_check_idx(nIdx)==EM_OK) idx = nIdx; // overwrite idx when ptr string matches any entry
#endif
    if (time_check_idx(idx) == EM_OK) {
        uint8_t len;
        time_meas_t * iTime = &hTime->measurement[idx];
        iTime->start_ns      = NOW;
        hTime->maxBaud_ns    = 0;
        iTime->count         = count;
        iTime->tick_start = HAL_GetTick();
        if (hTime->mode & SSSC) {
            char *str = cycle_string(cycle);
            count = strlen(str);
            len = MIN(count, TIME_MEAS_CHAR_PER_LINE);
            memcpy((void *)iTime->line, str, len);
        } else if (ptr != NULL) {
            len = strlen((char *)ptr);
            len = MIN(len, TIME_MEAS_CHAR_PER_LINE);
            memcpy((uint8_t *)iTime->line, ptr, len);
        } else {
            size_t len = sprintf((char *)cBuf, "%010ld: ", iTime->tick_start);
            memcpy(iTime->line, cBuf, len);
       }
        iTime->line[len] = 0;
        hTime->bytes_cnt += count;
        hTime->running   = true;
    }
    return idx; // start measurement on this idx
}

time_sidx_t time_stop(time_handle_t hdl, uint8_t *ptr) {
    // clang-format off
    if (!ptr) return TIME_SUBIDX_ERR;
    if (!_time.init) return TIME_SUBIDX_ERR;
    if (time_check_hdl(hdl) == EM_ERR) return TIME_SUBIDX_ERR;
    // clang-format on
    // Stop ohne Start: start_ns waere veraltet (oder 0) -> keine Messung
    time_single_t * hTime = &_time.time[hdl];
    if (!hTime->running) return TIME_SUBIDX_ERR;
    hTime->running = false;
    int8_t idx = hTime->idx;

    if (time_check_idx(idx)) {
         int8_t nIdx = time_search_start_str(hdl, (char*)ptr);
#if TIME_START_STR_RULES==1
        if (time_check_idx(nIdx)==EM_OK) idx = nIdx; // overwrite idx when ptr string matches any entry
#endif
        time_meas_t *iTime = &hTime->measurement[idx];
        uint8_t len = strlen((char *)ptr);
        len = MIN(len, TIME_MEAS_CHAR_PER_LINE);
        memcpy((uint8_t *)iTime->line, ptr, len);
        iTime->line[len] = 0;
        iTime->duration_ns = NOW-iTime->start_ns;
 #ifndef TIME_USE_SYSTICK
        if (iTime->duration_ns < 0) { // CYCCNT uebergelaufen
            iTime->duration_ns +=
                (int64_t)((1ULL << 32) * 1000000000ULL / _time.clk_Hz);
        }
#endif
        statistics_update(&iTime->sduration, iTime->duration_ns);
        float max_cnt = hTime->bytes_cnt;
        float baud = (iTime->start_ns - hTime->first_ns) / (max_cnt);
        if (baud > hTime->max_baud) {
            hTime->maxBaud_ns = iTime->duration_ns;
            hTime->max_baud = baud;
        }
        iTime->baud = (iTime->duration_ns > 0) ?
            iTime->count * 8000000000 /
            iTime->duration_ns : 0;
        iTime->tick_stop = HAL_GetTick();
        iTime->tick_duration = (iTime->tick_stop - iTime->tick_start);
        statistics_update(&iTime->stick_duration, (int64_t)iTime->tick_duration);
        hTime->idx = hTime->max +(hTime->idx + 1 - hTime->max) % (TIME_MEAS_CNT - hTime->max);
        if ((hTime->idx == TIME_MEAS_CNT) && (hTime->mode & ONESHOT)) {
            hTime->idx = -1;
            _time.doLoop = false;
        }
    }
    return  idx;
}

bool time_doLoop_get() { return _time.doLoop; };

void time_print(time_handle_t hdl, char *titel, bool python, bool timing) {
    // clang-format off
    if (!_time.init) return;
    if (time_check_hdl(hdl) == EM_ERR) return;
    // clang-format on

    print_e save;
    if (titel != NULL) {
        printf("%s" NL, titel);
    }
    time_single_t * hTime = &_time.time[hdl];
    printf("Handle %s" NL, hTime->name);
    if (python) {
        save = serial_mode_get();
        serial_mode_set(RAW);
        printf("# duration_tick, duration_ns, count, baud " NL);
        printf("data = {\"timing\":[" NL);
    } else {
        if (timing) {
            if (hTime->isTimeMeasure){
                printf("[//  text                        mean              cnt        max  " NL);
            } else {
                printf("[//    Text                   tick  duration_ns  count     baud " NL);
            }
        } else {
            if (hTime->mode & SSSC) {
                printf("[//    (      c  s  ss)        tick , duration_ns count  baud " NL);
            } else {
                printf("[//     tick, duration_ns count  baud " NL);
            }
        }
    }
    int64_t duration_ns = 0;
    uint32_t duration_tick = 0;
    uint32_t count = 0;
    int64_t baud = 0;
    // uint32_t tick_start = 0;

    for (uint8_t i = 0; i < TIME_MEAS_CNT; i++) {
        time_meas_t *iTime = &hTime->measurement[i];
        duration_ns = iTime->duration_ns;
        duration_tick = iTime->tick_duration;
        count = iTime->count;
        baud = iTime->baud;
        // tick_start = iTime->tick_start;
        if (python) {
            printf("    [ %4ld, %9" PRId64 ", %3ld, %8" PRId64 " ]," NL, duration_tick, duration_ns, count, baud);
        } else {
            if ((timing) | (hTime->mode & SSSC)) {
                char *txt = iTime->line;
                if (hTime->isTimeMeasure){
                    char *str = statistics_str(&iTime->sduration);
                    //char *str = statistics_str(&iTime->stick_duration);
                    printf("    [%-20s, %s ]," NL, txt, str);
                } else {
                    printf("    [ %4ld, %10" PRId64 ", %4ld, %8" PRId64 " ]," NL, duration_tick, duration_ns, count, baud);
                }

           } else {
                printf("    [ %4ld, %10" PRId64 ", %4ld, %8" PRId64 " ]," NL, duration_tick, duration_ns, count, baud);
            }
        }
    }
    if (python) {
        uint32_t maxTxTime_ns = (hTime->maxBaud_ns - hTime->first_ns);
        printf("]," NL);
        printf("    \"max_cnt\"       : %ld, " NL, hTime->bytes_cnt);
        printf("    \"maxTxTime_ns\"  : %ld, " NL, maxTxTime_ns);
        printf("    \"max_baud\"      : %f" NL, hTime->max_baud);
        printf("}" NL);
        serial_mode_set(save);
    } else {
        printf("]" NL);
    }
}
