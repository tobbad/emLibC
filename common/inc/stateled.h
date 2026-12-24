/*
 * d_ledline.h
 *
 *  Created on: Feb 19, 2025
 *      Author: TBA
 */

#ifndef INC_D_LEDLINE_H_
#define INC_D_LEDLINE_H_
#include "gpio_port.h"
#include "state.h"
#include "device.h"
typedef enum  {// with REGUALR_STATELD  0
    led_0,     // data 0
    led_1,     // data 1
    led_2,     // data 2
    led_3,     // data 3
    led_4,     // slot toggle
    led_5,     // cycle tpggle
    led_6,     // 1 when tx active
    led_7,     // 1 when rx active
    led_fehler,
    led_normal,
}stateled_e;

typedef enum  {     // debug enums
    ddata_0,        // 0 data 0
    ddata_1,        // 1 data 1
    ddata_2,        // 2 data 2
    ddata_3,        // 3 data 3
    ss_toggle,      // 4 subslot toggel
    slot_toggle,    // 5 slot toggle
    cycle_toggle,   // 6 cycle toggle
    tx_toggle,      // 7 1 when tx active
    rx_toggle,      // 8 1 when rx active
    cycle_upd,      // 9 0->1->0 when cycle is updated
}dstateled_e;

#define OFFSET 8
typedef enum {
    STATELED_DEV_NA =-1,
    STATELED_INBUILD,
    STATELED_EXTERN_0,
    STATELED_EXTERN_1,
    STATELED_CNT,
} state_led_e;

dev_handle_t stateled_init(state_t *state, gpio_port_t *port, uint16_t cycle_size, uint8_t bli_cnt);
void   stateled_deinit(dev_handle_t dev);
void   stateled_walking(dev_handle_t dev);
void   stateled_toggle_polarity(dev_handle_t dev);
em_msg stateled_set_mask(dev_handle_t dev,uint16_t mask);
em_msg stateled_set(dev_handle_t dev,uint16_t val);
em_msg stateled_toggle_port(dev_handle_t dev);
em_msg stateled_toggle_pin(dev_handle_t dev, stateled_e pinNr);
em_msg stateled_dtoggle_pin(dev_handle_t dev, stateled_e pinNr);
void   stateled_iterate(dev_handle_t dev);
void   stateled_show(dev_handle_t dev,system_state_e state);
em_msg stateled_on(dev_handle_t dev,uint8_t led_nr);
em_msg stateled_off(dev_handle_t dev,uint8_t led_nr);
em_msg stateled_all_off(dev_handle_t dev);
bool stateled_update(dev_handle_t dev,system_state_e state);

#endif /* INC_D_LEDLINE_H_ */
