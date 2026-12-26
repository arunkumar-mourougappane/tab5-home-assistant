// The ledger's pointer table (against a std::map under random inserts and deletes, with a table small enough to collide a lot) and the long-run schedule.
#include <unity.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "longrun_plan.h"
#include "ptr_table.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

struct E { uint32_t ptr; uint32_t v; };

static uint32_t g_seed = 12345;
static uint32_t rnd() { g_seed = g_seed * 1664525u + 1013904223u; return g_seed >> 8; }

void test_put_find_erase() {
  std::vector<E> mem(64);
  PtrTable<E> t;
  t.init(mem.data(), 64);
  TEST_ASSERT_TRUE(t.ready());
  TEST_ASSERT_NULL(t.find(0x3fc80000));
  TEST_ASSERT_TRUE(t.put({0x3fc80000, 1}));
  TEST_ASSERT_EQUAL_UINT32(1, t.find(0x3fc80000)->v);
  TEST_ASSERT_TRUE(t.put({0x3fc80000, 2}));   // same key: replaced, not added
  TEST_ASSERT_EQUAL_UINT32(2, t.find(0x3fc80000)->v);
  int live = 0;
  for (const E& e : mem) live += e.ptr != 0;
  TEST_ASSERT_EQUAL_INT(1, live);
  TEST_ASSERT_TRUE(t.erase(0x3fc80000));
  TEST_ASSERT_NULL(t.find(0x3fc80000));
  TEST_ASSERT_FALSE(t.erase(0x3fc80000));   // gone already
}

void test_random_ops_match_a_map() {
  std::vector<E> mem(256);
  PtrTable<E> t;
  t.init(mem.data(), 256);
  std::map<uint32_t, uint32_t> ref;
  for (int i = 0; i < 20000; i++) {
    const uint32_t key = 0x3fc00000u + (rnd() % 150) * 8;   // 150 keys in 256 slots: runs of collisions
    if (rnd() % 2) {
      const uint32_t v = rnd();
      TEST_ASSERT_TRUE(t.put({key, v}));
      ref[key] = v;
    } else {
      TEST_ASSERT_EQUAL(ref.erase(key) == 1, t.erase(key));
    }
    if (i % 97 == 0) {   // every key the map has is found with its value, and nothing else is
      for (const auto& kv : ref) {
        const E* e = t.find(kv.first);
        TEST_ASSERT_NOT_NULL(e);
        TEST_ASSERT_EQUAL_UINT32(kv.second, e->v);
      }
      size_t live = 0;
      for (const E& e : mem) live += e.ptr != 0;
      TEST_ASSERT_EQUAL_UINT32(ref.size(), live);
    }
  }
}

void test_delete_keeps_a_wrapped_run_reachable() {
  // Keys that share a home slot, then deleting the first: the rest must still be found, also when the run wraps past the end of the table.
  std::vector<E> mem(16);
  PtrTable<E> t;
  t.init(mem.data(), 16);
  std::vector<uint32_t> keys;
  for (uint32_t k = 0x3fc00008; keys.size() < 12; k += 8) keys.push_back(k);
  for (uint32_t k : keys) TEST_ASSERT_TRUE(t.put({k, k}));
  for (size_t i = 0; i < keys.size(); i += 2) TEST_ASSERT_TRUE(t.erase(keys[i]));
  for (size_t i = 0; i < keys.size(); i++) {
    if (i % 2) TEST_ASSERT_NOT_NULL(t.find(keys[i])); else TEST_ASSERT_NULL(t.find(keys[i]));
  }
}

void test_a_full_table_refuses_instead_of_looping() {
  std::vector<E> mem(8);
  PtrTable<E> t;
  t.init(mem.data(), 8);
  int ok = 0;
  for (uint32_t k = 0x3fc00008; k < 0x3fc00008 + 8 * 20; k += 8) ok += t.put({k, 1});
  TEST_ASSERT_EQUAL_INT(8, ok);   // eight slots, eight entries, then refused
}

void test_cycle_kinds_rotate_and_have_names() {
  std::set<std::string> names;
  for (uint32_t c = 0; c < 4; c++) names.insert(outage_name(outage_kind(c)));
  TEST_ASSERT_EQUAL_size_t(4, names.size());
  TEST_ASSERT_TRUE(outage_kind(0) == outage_kind(4));
  TEST_ASSERT_TRUE(outage_kind(3) == outage_kind(11));
  int dimmed = 0;
  for (uint32_t c = 0; c < 12; c++) dimmed += outage_dimmed(outage_kind(c));
  TEST_ASSERT_EQUAL_INT(3, dimmed);
}

void test_stop_times_fit_in_the_cycle() {
  for (uint32_t c = 0; c < 4; c++) {
    // Go, then the stop, then about a minute for Home Assistant, then the retries: all before After.
    const uint32_t end = long_step_start_s(LongStep::Go) + outage_stop_s(outage_kind(c)) + 60 + 40;
    TEST_ASSERT_TRUE_MESSAGE(end <= long_step_start_s(LongStep::After), outage_name(outage_kind(c)));
  }
  TEST_ASSERT_TRUE(long_step_start_s(LongStep::Done) < kCycleS);
}

void test_steps_run_in_order() {
  LongStep last = LongStep::Ui;
  for (uint32_t s = 0; s < kCycleS; s++) {
    const LongStep st = long_step_at(s);
    TEST_ASSERT_TRUE((uint8_t)st >= (uint8_t)last);
    TEST_ASSERT_TRUE(s >= long_step_start_s(st));
    last = st;
  }
  TEST_ASSERT_TRUE(last == LongStep::Done);
  TEST_ASSERT_TRUE(long_step_at(0) == LongStep::Ui);
  TEST_ASSERT_TRUE(long_step_at(120) == LongStep::Pre);
  TEST_ASSERT_TRUE(long_step_at(150) == LongStep::Go);
}


int main() {
  UNITY_BEGIN();
  RUN_TEST(test_put_find_erase);
  RUN_TEST(test_random_ops_match_a_map);
  RUN_TEST(test_delete_keeps_a_wrapped_run_reachable);
  RUN_TEST(test_a_full_table_refuses_instead_of_looping);
  RUN_TEST(test_cycle_kinds_rotate_and_have_names);
  RUN_TEST(test_stop_times_fit_in_the_cycle);
  RUN_TEST(test_steps_run_in_order);
  return UNITY_END();
}
