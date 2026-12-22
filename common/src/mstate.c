/*
 * mstate.c
 *
 *  Kompakte Variante von state.c, siehe mstate.h.
 */

#include "mstate.h"
#include "common.h"
#include "options.h"

_Static_assert(sizeof(mstate_t) == 8, "mstate_t muss 8 Byte gross sein");
_Static_assert(MAX_STATE_CNT == 16, "mstate_t hat genau 16 Tasten");

static crc_history_t history; // eigene History, unabhängig von state.c

// Zugriff ohne Prüfung: der Aufrufer garantiert nr < MAX_STATE_CNT
static key_state_e key_get(const mstate_t *state, uint8_t nr) {
    return (key_state_e)((state->state >> (2 * nr)) & STATE_MASK);
}

static void key_put(mstate_t *state, uint8_t nr, key_state_e ns) {
    uint8_t shift = 2 * nr;
    state->state = (state->state & ~((uint32_t)STATE_MASK << shift)) | ((uint32_t)ns << shift);
}

static uint8_t range_cnt(const mstate_t *state) { return state->last - state->first + 1; }

static bool in_range(const mstate_t *state, uint8_t nr) {
    return (nr >= state->first) && (nr <= state->last);
}

// Bitmaske über alle Tasten in [first, last]
static uint32_t range_mask(const mstate_t *state) {
    return (0xFFFFFFFFu >> (2 * (MAX_STATE_CNT - range_cnt(state)))) << (2 * state->first);
}

em_msg mstate_init(mstate_t *state) {
    EM_RETURN_IF_NULL(state, EM_ERR);
    memset(state, 0, sizeof(mstate_t));
    state->id = MSTATE_ID_INIT;
    state->first = 0;
    state->last = MAX_STATE_CNT - 1;
    return EM_OK;
}

em_msg mstate_check(const mstate_t *state) {
    EM_RETURN_IF_NULL(state, EM_ERR);
    EM_RETURN_IF(state->first > state->last, EM_ERR);
    return EM_OK;
}

em_msg mstate_reset(mstate_t *state) {
    if (mstate_check(state) != EM_OK)
        return EM_ERR;
    state->state = 0; // alle OFF
    state->dirty = false;
    return EM_OK;
}

// CRC über den ganzen mstate_t (inkl. dirty und id).
// Liefert STATE_CRC_INVALID bei ungültigem state.
// In der Firmware privat; für die Unit-Tests sichtbar (Deklaration in mstate.h).
#ifndef UNIT_TEST
static
#endif
uint16_t mstate_crc(const mstate_t *state) {
    if (mstate_check(state) != EM_OK)
        return STATE_CRC_INVALID;
    return common_crc16((const uint8_t *)state, sizeof(mstate_t));
}

// Leert die History der schon gesehenen states.
void mstate_history_reset(void) { common_reset_crc_history(&history); }

// Liefert EM_OK, wenn der state (Inhalt) schon einmal registriert wurde.
// Sonst wird er in die History (Ringpuffer, HISTORY_SIZE Einträge)
// aufgenommen und EM_ERR geliefert. Ungültiger state -> EM_ERR, ohne Eintrag.
em_msg mstate_register(const mstate_t *state) {
    if (mstate_check(state) != EM_OK)
        return EM_ERR;
    return common_crc_register(&history, mstate_crc(state));
}

// Liefert KEY_STATE_CNT bei ungültigem state oder Index.
key_state_e mstate_get(const mstate_t *state, uint8_t nr) {
    // clang-format off
    if (mstate_check(state) != EM_OK) return KEY_STATE_CNT;
    if (nr >= MAX_STATE_CNT) return KEY_STATE_CNT;
    // clang-format on
    return key_get(state, nr);
}

em_msg mstate_set_key(mstate_t *state, uint8_t nr, key_state_e ns) {
    // clang-format off
    if (mstate_check(state) != EM_OK) return EM_ERR;
    if (!in_range(state, nr)) return EM_ERR;
    if (ns >= KEY_STATE_CNT) return EM_ERR;
    // clang-format on
    if (key_get(state, nr) != ns) {
        key_put(state, nr, ns);
        state->dirty = true;
    }
    return EM_OK;
}

// Übernimmt Bereich und Tasten von from; to ist danach nicht dirty.
em_msg mstate_set_state(const mstate_t *from, mstate_t *to) {
    // clang-format off
    if (mstate_check(from) != EM_OK) return EM_ERR;
    if (mstate_check(to) != EM_OK) return EM_ERR;
    // clang-format on
    uint32_t mask = range_mask(from);
    to->first = from->first;
    to->last = from->last;
    to->state = (to->state & ~mask) | (from->state & mask);
    to->dirty = false;
    return EM_OK;
}

em_msg mstate_set_key_by_idx(mstate_t *state, uint8_t nr, key_state_e new_state) {
    return mstate_set_key(state, nr, new_state);
}

key_state_e mstate_get_key_by_idx(const mstate_t *state, uint8_t idx) {
    return mstate_get(state, idx);
}

em_msg mstate_set_key_by_lbl(mstate_t *state, char lbl, key_state_e new_state) {
    int8_t idx = mstate_ch2idx(state, lbl);
    if (idx < 0)
        return EM_ERR;
    return mstate_set_key(state, idx, new_state);
}

key_state_e mstate_get_key_by_lbl(const mstate_t *state, char ch) {
    int8_t idx = mstate_ch2idx(state, ch);
    if (idx < 0)
        return KEY_STATE_CNT;
    return mstate_get(state, idx);
}

em_msg mstate_propagate(mstate_t *state, uint8_t idx) {
    // clang-format off
    if (mstate_check(state) != EM_OK) return EM_ERR;
    if (!in_range(state, idx)) return EM_ERR;
    // clang-format on
    key_put(state, idx, (key_state_e)((key_get(state, idx) + 1) % KEY_STATE_CNT));
    state->dirty = true;
    return EM_OK;
}

em_msg mstate_propagate_by_lbl(mstate_t *state, char ch) {
    int8_t idx = mstate_ch2idx(state, ch);
    if (idx < 0)
        return EM_ERR;
    return mstate_propagate(state, idx);
}

em_msg mstate_propagate_by_idx(mstate_t *state, int8_t idx) {
    if (idx < 0)
        return EM_ERR;
    return mstate_propagate(state, idx);
}

// Label ('0'..'9', 'A'..'F') -> Index; EM_ERR wenn unbekannt oder ausserhalb
// des gültigen Bereichs.
int8_t mstate_ch2idx(const mstate_t *state, char ch) {
    if (mstate_check(state) != EM_OK)
        return EM_ERR;
    for (uint8_t idx = state->first; idx <= state->last; idx++) {
        if (ch == int2hchar(idx))
            return idx;
    }
    return EM_ERR;
}

// Setzt alle Tasten im gültigen Bereich, die übrigen werden OFF. Bereich und id
// bleiben erhalten. Enthält u32 im Bereich den ungültigen Wert 3 -> EM_ERR,
// state bleibt unverändert.
em_msg mstate_set_u32(mstate_t *state, uint32_t u32) {
    if (mstate_check(state) != EM_OK)
        return EM_ERR;
    u32 &= range_mask(state);
    EM_RETURN_IF((u32 & (u32 >> 1) & 0x55555555u) != 0, EM_ERR);
    if (state->state != u32) {
        state->state = u32;
        state->dirty = true;
    }
    return EM_OK;
}

// Tasten ausserhalb des gültigen Bereichs erscheinen als OFF.
// Ungültiger state -> 0xFFFFFFFF (kein gültiger Wert, da jede Taste 3 wäre).
uint32_t mstate_get_u32(const mstate_t *state) {
    if (mstate_check(state) != EM_OK)
        return (uint32_t)EM_ERR;
    return state->state & range_mask(state);
}

// Kopiert nur die Tasten; die Bereiche müssen gleich lang sein, dürfen aber
// verschoben sein.
em_msg mstate_copy(const mstate_t *from, mstate_t *to) {
    // clang-format off
    if (mstate_check(from) != EM_OK) return EM_ERR;
    if (mstate_check(to) != EM_OK) return EM_ERR;
    if (range_cnt(from) != range_cnt(to)) return EM_ERR;
    // clang-format on
    for (uint8_t f = from->first, t = to->first; f <= from->last; f++, t++) {
        if (mstate_set_key(to, t, key_get(from, f)) != EM_OK)
            return EM_ERR;
    }
    return EM_OK;
}

// Schaltet jede Taste in ref um den Wert in add weiter.
// Liefert EM_TRUE, wenn sich etwas geändert hat, sonst EM_OK.
em_msg mstate_add(mstate_t *ref, const mstate_t *add) {
    // clang-format off
    if (mstate_check(ref) != EM_OK) return EM_ERR;
    if (mstate_check(add) != EM_OK) return EM_ERR;
    if (range_cnt(ref) != range_cnt(add)) return EM_ERR;
    // clang-format on
    ref->dirty = false;
    ref->id++;
    for (uint8_t r = ref->first, a = add->first; r <= ref->last; r++, a++) {
        key_state_e step = key_get(add, a);
        if ((step == BLINKING) || (step == ON)) {
            key_put(ref, r, (key_state_e)((key_get(ref, r) + step) % KEY_STATE_CNT));
            ref->dirty = true;
        }
    }
    return ref->dirty ? EM_TRUE : EM_OK;
}

// EM_OK wenn alle Tasten gleich sind, sonst EM_ERR.
em_msg mstate_is_same(const mstate_t *last, const mstate_t *cur) {
    // clang-format off
    if (mstate_check(last) != EM_OK) return EM_ERR;
    if (mstate_check(cur) != EM_OK) return EM_ERR;
    if (range_cnt(last) != range_cnt(cur)) return EM_ERR;
    // clang-format on
    uint32_t l = mstate_get_u32(last) >> (2 * last->first);
    uint32_t c = mstate_get_u32(cur) >> (2 * cur->first);
    return (l == c) ? EM_OK : EM_ERR;
}

// diff = Schritte, die ref mit mstate_add() in state überführen.
// Liefert EM_TRUE bei Unterschieden, sonst EM_OK.
em_msg mstate_diff(const mstate_t *ref, const mstate_t *state, mstate_t *diff) {
    // clang-format off
    if (mstate_check(ref) != EM_OK) return EM_ERR;
    if (mstate_check(state) != EM_OK) return EM_ERR;
    if (mstate_check(diff) != EM_OK) return EM_ERR;
    if (range_cnt(ref) != range_cnt(state)) return EM_ERR;
    if (range_cnt(ref) != range_cnt(diff)) return EM_ERR;
    // clang-format on
    bool changed = false;
    uint8_t cnt = range_cnt(ref);
    for (uint8_t i = 0; i < cnt; i++) {
        key_state_e d = state_key_diff(key_get(ref, ref->first + i), key_get(state, state->first + i));
        key_put(diff, diff->first + i, d);
        changed |= (d != OFF);
    }
    diff->id = state->id;
    diff->dirty = changed;
    return changed ? EM_TRUE : EM_OK;
}

/*
 * Übernimmt die Tasten und die id von from nach to. Bei einem Unterschied wird
 * to dirty. Liefert das dirty von to (also auch true, wenn to schon vorher
 * dirty war), bei ungültigen Argumenten false.
 */
bool mstate_merge(const mstate_t *from, mstate_t *to) {
    if (mstate_copy(from, to) != EM_OK)
        return false;
    to->id = from->id;
    return to->dirty;
}

em_msg mstate_print(const mstate_t *state, const char *title, bool doLong, cycle_t *cycle) {
    if (mstate_check(state) != EM_OK)
        return EM_ERR;
    if ((title != NULL) && (doLong)) {
        cycle_text_print(cycle, title);
    }
    if (doLong) {
        printf("first=%d, cnt=%d, " NL, state->first, range_cnt(state));
        printf("label = ");
        for (uint8_t i = 0; i < MAX_STATE_CNT; i++) {
            printf(" %c  ", int2hchar(i));
        }
        printf(NL);
    }
    printf("State = ");
    for (uint8_t i = 0; i < MAX_STATE_CNT; i++) {
        printf("%s ", state_key_string(key_get(state, i)));
    }
    printf(NL);
    if (doLong) {
        printf("%s (id=0x%04x)" NL, state->dirty ? "Dirty" : "Not dirty", state->id);
    }
    return EM_OK;
}

bool mstate_get_dirty(const mstate_t *state) {
    if (mstate_check(state) != EM_OK)
        return false;
    return state->dirty;
}

em_msg mstate_set_undirty(mstate_t *state) {
    if (mstate_check(state) != EM_OK)
        return EM_ERR;
    state->dirty = false;
    return EM_OK;
}

em_msg mstate_set_dirty(mstate_t *state) {
    if (mstate_check(state) != EM_OK)
        return EM_ERR;
    state->dirty = true;
    return EM_OK;
}

// Ungültiger state -> 0xFF
uint8_t mstate_get_first(const mstate_t *state) {
    if (mstate_check(state) != EM_OK)
        return (uint8_t)EM_ERR;
    return state->first;
}

// Ungültiger state -> 0 (ein gültiger Bereich hat mindestens eine Taste)
uint8_t mstate_get_cnt(const mstate_t *state) {
    if (mstate_check(state) != EM_OK)
        return 0;
    return range_cnt(state);
}

// Verschiebt nur die untere Grenze; last bleibt, cnt ändert sich also mit.
em_msg mstate_set_first(mstate_t *state, uint8_t nr) {
    // clang-format off
    if (mstate_check(state) != EM_OK) return EM_ERR;
    if (nr > state->last) return EM_ERR;
    // clang-format on
    state->first = nr;
    return EM_OK;
}

// Setzt last so, dass ab first cnt Tasten gültig sind.
em_msg mstate_set_cnt(mstate_t *state, uint8_t cnt) {
    if (mstate_check(state) != EM_OK)
        return EM_ERR;
    return mstate_set_range(state, state->first, cnt);
}

// Setzt beide Grenzen, unabhängig vom bisherigen Bereich.
em_msg mstate_set_range(mstate_t *state, uint8_t first, uint8_t cnt) {
    EM_RETURN_IF_NULL(state, EM_ERR);
    EM_RETURN_IF(first >= MAX_STATE_CNT, EM_ERR);
    EM_RETURN_IF((cnt == 0) || (cnt > MAX_STATE_CNT - first), EM_ERR);
    state->first = first;
    state->last = first + cnt - 1;
    return EM_OK;
}
