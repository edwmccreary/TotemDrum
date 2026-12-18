#include "totem/app/HoldDetector.h"
#include "totem/app/UndoHistory.h"

#include <doctest/doctest.h>

using namespace totem::app;

TEST_CASE("UndoHistory returns snapshots newest first and keeps only the last Depth") {
    UndoHistory<int, 8> history;
    int out = 0;
    CHECK_FALSE(history.pop(out));

    for (int i = 1; i <= 10; ++i)
        history.push(i);
    CHECK(history.size() == 8);

    for (int expected = 10; expected >= 3; --expected) {
        REQUIRE(history.pop(out));
        CHECK(out == expected);
    }
    CHECK_FALSE(history.pop(out)); // 1 and 2 were discarded
}

TEST_CASE("HoldDetector fires once after the hold time, not on a short press") {
    using namespace std::chrono_literals;
    HoldDetector hold(1s);
    const auto t0 = HoldDetector::Clock::now();

    hold.press(t0);
    CHECK_FALSE(hold.poll(t0 + 500ms));
    hold.release();
    CHECK_FALSE(hold.poll(t0 + 2s)); // released early

    hold.press(t0);
    CHECK_FALSE(hold.poll(t0 + 999ms));
    CHECK(hold.poll(t0 + 1s));
    CHECK_FALSE(hold.poll(t0 + 3s)); // only once per press
}
