/*
 * mstate.h
 *
 *  Kompakte Variante von state.h (7 statt 36 Byte): alle Tastenzustände liegen
 *  als 2-Bit-Felder in einem uint32_t. Labels gibt es nicht, das Label einer
 *  Taste ist immer ihr Index als Hex-Ziffer ('0'..'F').
 */

#ifndef INC_MSTATE_H_
#define INC_MSTATE_H_
#include "common.h"
#include "cycle.h"
#include "state.h" // key_state_e, MAX_STATE_CNT, STATE_MASK, state_key_diff(), ...
#ifdef __cplusplus
extern "C" {
#endif

#define MSTATE_ID_INIT 0x7FFFu // id hat nur 15 Bit, das MSB ist dirty

/*
 * Die Bitfelder werden ab dem LSB belegt (GCC/Clang auf ARM und x86, little
 * endian): k0 = Bit 0..1 von state, dirty = Bit 15 des id-Worts.
 *
 * packed: keine Füllbytes, die Struktur darf an jeder Adresse liegen. Darum nie
 * einen uint32_t* auf state bilden, immer über mstate_t zugreifen.
 */
typedef struct __attribute__((packed)) mstate_s {
    union {
        uint32_t state; // alle 16 Tasten, Taste n in Bit 2n..2n+1
        struct {        // je Taste ein key_state_e: 0=OFF, 1=BLINKING, 2=ON
            uint32_t k0 : 2;
            uint32_t k1 : 2;
            uint32_t k2 : 2;
            uint32_t k3 : 2;
            uint32_t k4 : 2;
            uint32_t k5 : 2;
            uint32_t k6 : 2;
            uint32_t k7 : 2;
            uint32_t k8 : 2;
            uint32_t k9 : 2;
            uint32_t ka : 2;
            uint32_t kb : 2;
            uint32_t kc : 2;
            uint32_t kd : 2;
            uint32_t ke : 2;
            uint32_t kf : 2;
        };
    };
    uint16_t id : 15;   // Zähler, läuft bei 0x7FFF auf 0 über
    uint16_t dirty : 1; // MSB
    uint8_t first : 4;  // range: tiefste gültige Taste (0..15)
    uint8_t last : 4;   // range: höchste gültige Taste (0..15), inklusive
} mstate_t;             // 7 Byte

int8_t mstate_ch2idx(const mstate_t *state, char ch);
em_msg mstate_init(mstate_t *state);
em_msg mstate_reset(mstate_t *state);
em_msg mstate_check(const mstate_t *state);
em_msg mstate_register(const mstate_t *state);
void mstate_history_reset(void);
em_msg mstate_set_key(mstate_t *state, uint8_t nr, key_state_e new_state);
key_state_e mstate_get(const mstate_t *state, uint8_t nr);
em_msg mstate_set_state(const mstate_t *from, mstate_t *to);
key_state_e mstate_get_key_by_lbl(const mstate_t *state, char ch);
key_state_e mstate_get_key_by_idx(const mstate_t *state, uint8_t idx);
em_msg mstate_set_key_by_idx(mstate_t *state, uint8_t nr, key_state_e new_state);
em_msg mstate_set_key_by_lbl(mstate_t *state, char ch, key_state_e new_state);
em_msg mstate_propagate(mstate_t *state, uint8_t idx);
em_msg mstate_propagate_by_lbl(mstate_t *state, char ch);
em_msg mstate_propagate_by_idx(mstate_t *state, int8_t idx);
em_msg mstate_set_u32(mstate_t *state, uint32_t u32);
uint32_t mstate_get_u32(const mstate_t *state);
em_msg mstate_copy(const mstate_t *from, mstate_t *to);
em_msg mstate_is_same(const mstate_t *last, const mstate_t *cur);
em_msg mstate_diff(const mstate_t *ref, const mstate_t *state, mstate_t *diff);
em_msg mstate_add(mstate_t *ref, const mstate_t *add);
bool mstate_merge(const mstate_t *from, mstate_t *to);
em_msg mstate_print(const mstate_t *state, const char *title, bool doLong, cycle_t *cycle);
bool mstate_get_dirty(const mstate_t *state);
em_msg mstate_set_dirty(mstate_t *state);
em_msg mstate_set_undirty(mstate_t *state);
uint8_t mstate_get_first(const mstate_t *state);
uint8_t mstate_get_cnt(const mstate_t *state);
em_msg mstate_set_first(mstate_t *state, uint8_t nr);
em_msg mstate_set_cnt(mstate_t *state, uint8_t cnt);
em_msg mstate_set_range(mstate_t *state, uint8_t first, uint8_t cnt);
// only for Debug
#ifdef UNIT_TEST
uint16_t mstate_crc(const mstate_t *state);
#endif

#ifdef __cplusplus
}
#endif

#endif /* INC_MSTATE_H_ */
