// SPDX-License-Identifier: MIT
#include "admin_core/refresh_gate.hpp"

#include <gtest/gtest.h>

using beachref::admin::RefreshGate;

TEST(RefreshGate, FirstCallIsDue) {
  RefreshGate gate;
  EXPECT_TRUE(gate.due(0, 5000));
}

TEST(RefreshGate, UnchangedRevisionWaitsForThePeriod) {
  RefreshGate gate(1000);
  ASSERT_TRUE(gate.due(7, 10000));
  EXPECT_FALSE(gate.due(7, 10150));  // polls in between: nothing to rebuild
  EXPECT_FALSE(gate.due(7, 10999));
  EXPECT_TRUE(gate.due(7, 11000));   // the clock: once a second
  EXPECT_FALSE(gate.due(7, 11500));
}

TEST(RefreshGate, NewRevisionIsDueAtOnce) {
  RefreshGate gate(1000);
  ASSERT_TRUE(gate.due(1, 0));
  EXPECT_TRUE(gate.due(2, 150));     // a point: no wait for the period
  EXPECT_FALSE(gate.due(2, 300));
  EXPECT_FALSE(gate.due(2, 1149));   // the period restarts at the rebuild
  EXPECT_TRUE(gate.due(2, 1150));
}

TEST(RefreshGate, RevisionWrapCountsAsAChange) {
  RefreshGate gate;
  ASSERT_TRUE(gate.due(0xFFFFFFFFu, 0));
  EXPECT_TRUE(gate.due(0, 10));
}

TEST(RefreshGate, ClockGoingBackRebuilds) {
  RefreshGate gate(1000);
  ASSERT_TRUE(gate.due(3, 50000));
  EXPECT_TRUE(gate.due(3, 1000));    // never stuck until the old time comes back
  EXPECT_FALSE(gate.due(3, 1500));
}
