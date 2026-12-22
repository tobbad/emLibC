/*
 * mstate_test.cpp
 */
#include "mstate.h"
#include "gtest/gtest.h"
#include <cstring>
#include <stdint.h>

class MStateTest : public ::testing::Test {
  protected:
    mstate_t s;
    void SetUp() override {
        mstate_history_reset();
        mstate_init(&s);
    }
};

// --- Speicherlayout --------------------------------------------------------
TEST_F(MStateTest, Layout) {
    EXPECT_EQ(sizeof(mstate_t), 8u);
    s.state = 0;
    s.k0 = ON;
    s.kf = BLINKING;
    EXPECT_EQ(s.state, 0x40000002u);

    uint8_t raw[sizeof(mstate_t)];
    s.id = 0x1234;
    s.dirty = 1;
    s.first = 2;
    s.last = 7;
    memcpy(raw, &s, sizeof(s));
    uint16_t idw;
    memcpy(&idw, &raw[4], sizeof(idw));
    EXPECT_EQ(idw, 0x9234); // dirty ist das MSB
    EXPECT_EQ(raw[6], 0x72);
}

TEST_F(MStateTest, BitfieldsMatchIndex) {
    for (uint8_t i = 0; i < MAX_STATE_CNT; i++)
        mstate_set_key(&s, i, (key_state_e)(i % 3));
    const uint32_t k[] = {s.k0, s.k1, s.k2, s.k3, s.k4, s.k5, s.k6, s.k7,
                     s.k8, s.k9, s.ka, s.kb, s.kc, s.kd, s.ke, s.kf};
    for (int i = 0; i < MAX_STATE_CNT; i++)
        EXPECT_EQ(k[i], (uint32_t)(i % 3)) << i;
}

// --- Init / Reset / ungültige Argumente ------------------------------------
TEST_F(MStateTest, InitAndReset) {
    EXPECT_EQ(mstate_init(nullptr), EM_ERR);
    EXPECT_EQ(mstate_get_first(&s), 0);
    EXPECT_EQ(mstate_get_cnt(&s), MAX_STATE_CNT);
    EXPECT_FALSE(mstate_get_dirty(&s));
    EXPECT_EQ(mstate_get_u32(&s), 0u);
    mstate_propagate_by_idx(&s, 3);
    EXPECT_TRUE(mstate_get_dirty(&s));
    EXPECT_EQ(mstate_reset(&s), EM_OK);
    EXPECT_EQ(mstate_get_u32(&s), 0u);
    EXPECT_FALSE(mstate_get_dirty(&s));
    EXPECT_EQ(mstate_print(&s, "State", true, nullptr), EM_OK);
}

TEST_F(MStateTest, NullAndInvalid) {
    mstate_t bad = s;
    bad.first = 5;
    bad.last = 4;
    for (mstate_t *p : {(mstate_t *)nullptr, &bad}) {
        EXPECT_EQ(mstate_check(p), EM_ERR);
        EXPECT_EQ(mstate_reset(p), EM_ERR);
        EXPECT_EQ(mstate_get(p, 0), KEY_STATE_CNT);
        EXPECT_EQ(mstate_set_key(p, 4, ON), EM_ERR);
        EXPECT_EQ(mstate_propagate_by_lbl(p, '4'), EM_ERR);
        EXPECT_FALSE(mstate_get_dirty(p));
        EXPECT_FALSE(mstate_merge(&s, p));
        EXPECT_EQ(mstate_is_same(&s, p), EM_ERR);
        EXPECT_EQ(mstate_crc(p), STATE_CRC_INVALID);
        EXPECT_EQ(mstate_register(p), EM_ERR);
        EXPECT_EQ(mstate_print(p, "x", true, nullptr), EM_ERR);
    }
}

// --- Tasten ----------------------------------------------------------------
TEST_F(MStateTest, SetKeyRejectsInvalid) {
    EXPECT_EQ(mstate_set_key(&s, MAX_STATE_CNT, ON), EM_ERR);
    EXPECT_EQ(mstate_set_key(&s, 0, KEY_STATE_CNT), EM_ERR);
    EXPECT_EQ(mstate_propagate_by_idx(&s, -1), EM_ERR);
    EXPECT_EQ(mstate_get(&s, MAX_STATE_CNT), KEY_STATE_CNT);
    EXPECT_FALSE(mstate_get_dirty(&s));
    EXPECT_EQ(mstate_set_key(&s, 0, OFF), EM_OK); // keine Änderung
    EXPECT_FALSE(mstate_get_dirty(&s));
}

TEST_F(MStateTest, PropagateByIdxAndLbl) {
    for (uint8_t i = 0; i < MAX_STATE_CNT; i++) {
        char lbl = int2hchar(i);
        EXPECT_EQ(mstate_ch2idx(&s, lbl), i);
        EXPECT_EQ(mstate_propagate_by_idx(&s, i), EM_OK);
        EXPECT_EQ(mstate_get_key_by_lbl(&s, lbl), BLINKING);
        EXPECT_EQ(mstate_propagate_by_lbl(&s, lbl), EM_OK);
        EXPECT_EQ(mstate_get_key_by_idx(&s, i), ON);
    }
    EXPECT_EQ(mstate_get_u32(&s), 0xAAAAAAAAu);
    mstate_propagate(&s, 15);
    EXPECT_EQ(mstate_get_u32(&s), 0x2AAAAAAAu);
    EXPECT_EQ(mstate_ch2idx(&s, '!'), EM_ERR);
}

// --- Bereich ---------------------------------------------------------------
TEST_F(MStateTest, Range) {
    EXPECT_EQ(mstate_set_first(&s, 2), EM_OK);
    EXPECT_EQ(mstate_set_cnt(&s, 6), EM_OK);
    EXPECT_EQ(s.first, 2);
    EXPECT_EQ(s.last, 7);
    EXPECT_EQ(mstate_get_cnt(&s), 6);
    for (uint8_t i = 0; i < MAX_STATE_CNT; i++)
        EXPECT_EQ(mstate_set_key(&s, i, ON), (i >= 2 && i <= 7) ? EM_OK : EM_ERR);
    EXPECT_EQ(mstate_get_u32(&s), 0x0000AAA0u);
    EXPECT_EQ(mstate_ch2idx(&s, '1'), EM_ERR);
    EXPECT_EQ(mstate_ch2idx(&s, '8'), EM_ERR);

    EXPECT_EQ(mstate_set_first(&s, 8), EM_ERR);
    EXPECT_EQ(mstate_set_cnt(&s, 0), EM_ERR);
    EXPECT_EQ(mstate_set_cnt(&s, 15), EM_ERR);
    EXPECT_EQ(mstate_set_range(&s, 16, 1), EM_ERR);
    EXPECT_EQ(mstate_get_cnt(&s), 6);
    EXPECT_EQ(mstate_set_range(&s, 15, 1), EM_OK);
    EXPECT_EQ(mstate_get_cnt(&s), 1);
}

TEST_F(MStateTest, SetU32) {
    EXPECT_EQ(mstate_set_u32(&s, 0x80000001u), EM_OK);
    EXPECT_EQ(s.k0, BLINKING);
    EXPECT_EQ(s.kf, ON);
    EXPECT_TRUE(mstate_get_dirty(&s));
    EXPECT_EQ(mstate_set_u32(&s, 0x30u), EM_ERR); // Wert 3 ist ungültig
    EXPECT_EQ(mstate_get_u32(&s), 0x80000001u);
    mstate_set_range(&s, 1, 2);
    EXPECT_EQ(mstate_set_u32(&s, 0xAAAAAAAAu), EM_OK);
    EXPECT_EQ(s.state, 0x28u);
}

// --- copy / merge / diff / add ---------------------------------------------
TEST_F(MStateTest, DiffThenAddConverges) {
    mstate_t a, b, d;
    mstate_init(&a);
    mstate_init(&b);
    mstate_init(&d);
    mstate_set_u32(&d, 0xAAAAAAAAu); // alte Werte müssen überschrieben werden
    for (uint8_t i = 0; i < 9; i++) {
        mstate_set_key(&a, i, (key_state_e)(i / 3));
        mstate_set_key(&b, i, (key_state_e)(i % 3));
    }
    EXPECT_EQ(mstate_is_same(&a, &b), EM_ERR);
    EXPECT_EQ(mstate_diff(&a, &b, &d), EM_TRUE);
    EXPECT_EQ(mstate_add(&a, &d), EM_TRUE);
    EXPECT_EQ(mstate_is_same(&a, &b), EM_OK);
    EXPECT_EQ(a.id, 0); // 0x7FFF + 1 läuft über, ohne dirty zu berühren
    EXPECT_EQ(mstate_diff(&a, &b, &d), EM_OK);
    EXPECT_EQ(mstate_get_u32(&d), 0u);
    EXPECT_EQ(mstate_add(&a, &d), EM_OK);
    EXPECT_FALSE(mstate_get_dirty(&a));
}

TEST_F(MStateTest, MergeCopiesKeysAndId) {
    mstate_t to;
    mstate_init(&to);
    s.id = 42;
    EXPECT_FALSE(mstate_merge(&s, &to));
    EXPECT_EQ(to.id, 42);
    mstate_set_key(&s, 7, ON);
    EXPECT_TRUE(mstate_merge(&s, &to));
    EXPECT_EQ(mstate_is_same(&s, &to), EM_OK);
}

TEST_F(MStateTest, ShiftedRanges) {
    mstate_t to;
    mstate_init(&to);
    mstate_set_range(&s, 0, 4);
    mstate_set_range(&to, 12, 4);
    mstate_set_u32(&s, 0x92u);
    EXPECT_EQ(mstate_copy(&s, &to), EM_OK);
    EXPECT_EQ(to.state, 0x92000000u);
    EXPECT_EQ(mstate_is_same(&s, &to), EM_OK);
    mstate_set_cnt(&to, 3);
    EXPECT_EQ(mstate_copy(&s, &to), EM_ERR);
    EXPECT_EQ(mstate_set_state(&s, &to), EM_OK);
    EXPECT_EQ(mstate_get_cnt(&to), 4);
    EXPECT_EQ(mstate_is_same(&s, &to), EM_OK);
    EXPECT_FALSE(mstate_get_dirty(&to));
}

// --- History ---------------------------------------------------------------
TEST_F(MStateTest, Register) {
    EXPECT_EQ(mstate_register(&s), EM_ERR); // neu
    EXPECT_EQ(mstate_register(&s), EM_OK);  // schon gesehen
    s.id = 1;
    EXPECT_EQ(mstate_register(&s), EM_ERR);
    s.dirty = 1;
    EXPECT_EQ(mstate_register(&s), EM_ERR);
    mstate_history_reset();
    EXPECT_EQ(mstate_register(&s), EM_ERR);
}
