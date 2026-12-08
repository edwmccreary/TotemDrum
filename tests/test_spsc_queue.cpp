#include "totem/engine/SpscQueue.h"

#include <doctest/doctest.h>

#include <thread>

using totem::SpscQueue;

TEST_CASE("SpscQueue preserves order and reports full/empty") {
    SpscQueue<int, 4> q;
    int out = 0;
    CHECK_FALSE(q.tryPop(out));
    for (int i = 0; i < 4; ++i)
        CHECK(q.tryPush(i));
    CHECK_FALSE(q.tryPush(99));
    for (int i = 0; i < 4; ++i) {
        REQUIRE(q.tryPop(out));
        CHECK(out == i);
    }
    CHECK_FALSE(q.tryPop(out));
}

TEST_CASE("SpscQueue transfers every item between two threads") {
    SpscQueue<int, 64> q;
    constexpr int kCount = 200000;
    std::thread producer([&] {
        for (int i = 0; i < kCount; ++i)
            while (!q.tryPush(i)) {
            }
    });
    int expected = 0;
    bool inOrder = true;
    while (expected < kCount) {
        int v = 0;
        if (q.tryPop(v)) {
            inOrder = inOrder && v == expected;
            ++expected;
        }
    }
    producer.join();
    CHECK(inOrder);
}
