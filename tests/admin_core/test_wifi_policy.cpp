// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "admin_core/wifi_policy.hpp"

using namespace beachref::admin;
using Kind = WifiAction::Kind;
using State = WifiPolicy::State;

namespace {

std::string str(const std::vector<WifiAction>& actions) {
  std::string s;
  for (const WifiAction& a : actions) {
    if (!s.empty()) s += ",";
    switch (a.kind) {
      case Kind::Connect: s += "connect:" + a.ssid; break;
      case Kind::Disconnect: s += "disconnect"; break;
      case Kind::StartAp: s += "ap_on"; break;
      case Kind::StopAp: s += "ap_off"; break;
    }
  }
  return s;
}

const std::vector<SavedNetwork> kTwo{{"Phone", 5}, {"Home", 1}};

}  // namespace

TEST(WifiPolicy, NoSavedNetworksStartsHotspotAtOnce) {
  WifiPolicy p;
  EXPECT_EQ(str(p.start({}, 0)), "ap_on");
  EXPECT_TRUE(p.ap_active());
  EXPECT_EQ(p.state(), State::Idle);
  EXPECT_EQ(str(p.tick(100000, 0)), "");  // nothing to retry
}

TEST(WifiPolicy, ConnectsToFirstNetworkWithoutHotspot) {
  WifiPolicy p;
  EXPECT_EQ(str(p.start(kTwo, 0)), "connect:Phone");
  EXPECT_EQ(str(p.connected("Phone", 3000)), "");
  EXPECT_EQ(p.state(), State::Connected);
  EXPECT_FALSE(p.ap_active());
  EXPECT_EQ(str(p.tick(60000, 0)), "");
}

TEST(WifiPolicy, CyclesNetworksThenHotspotAfterWindow) {
  WifiPolicy p;
  EXPECT_EQ(str(p.start(kTwo, 0)), "connect:Phone");
  EXPECT_EQ(str(p.connect_failed(3000)), "connect:Home");
  EXPECT_EQ(str(p.connect_failed(6000)), "connect:Phone");  // still inside 15 s: cycle
  EXPECT_EQ(str(p.tick(14999, 0)), "");
  EXPECT_EQ(str(p.tick(15000, 0)), "ap_on");               // window over, attempt continues
  EXPECT_EQ(p.state(), State::Connecting);
  EXPECT_EQ(str(p.connect_failed(16000)), "connect:Home");
  EXPECT_EQ(str(p.connect_failed(17000)), "");             // full pass failed: wait
  EXPECT_EQ(p.state(), State::Idle);
  EXPECT_EQ(str(p.tick(76999, 0)), "");
  EXPECT_EQ(str(p.tick(77000, 1)), "");                    // a phone is on the hotspot
  EXPECT_EQ(str(p.tick(90000, 0)), "connect:Phone");
}

TEST(WifiPolicy, FailureAfterWindowStartsHotspotAndKeepsTrying) {
  WifiPolicy p;
  p.start(kTwo, 0);
  EXPECT_EQ(str(p.connect_failed(15500)), "ap_on,connect:Home");
}

TEST(WifiPolicy, AttemptTimeout) {
  WifiPolicy p;
  p.start(kTwo, 0);
  EXPECT_EQ(str(p.tick(11999, 0)), "");
  EXPECT_EQ(str(p.tick(12000, 0)), "disconnect,connect:Home");
}

TEST(WifiPolicy, HotspotLingersAfterConnecting) {
  WifiPolicy p;
  p.start({}, 0);
  EXPECT_EQ(str(p.networks_changed({{"Phone", 0}}, 5000)), "connect:Phone");  // added from the page
  EXPECT_TRUE(p.ap_active());
  p.connected("Phone", 8000);
  EXPECT_EQ(str(p.tick(17999, 1)), "");
  EXPECT_EQ(str(p.tick(18000, 1)), "ap_off");
  EXPECT_FALSE(p.ap_active());
}

TEST(WifiPolicy, LinkLostRetriesThenHotspot) {
  WifiPolicy p;
  p.start(kTwo, 0);
  p.connected("Phone", 1000);
  EXPECT_EQ(str(p.connect_failed(100000)), "connect:Phone");
  EXPECT_FALSE(p.ap_active());
  EXPECT_EQ(str(p.connect_failed(105000)), "connect:Home");
  EXPECT_EQ(str(p.tick(115000, 0)), "ap_on");
}

TEST(WifiPolicy, LinkLostCancelsScheduledHotspotStop) {
  WifiPolicy p;
  p.start({}, 0);
  p.networks_changed({{"Phone", 0}}, 1000);
  p.connected("Phone", 2000);
  p.connect_failed(3000);
  p.connected("Phone", 30000);  // reconnect: linger restarts from here
  EXPECT_EQ(str(p.tick(39999, 0)), "");
  EXPECT_EQ(str(p.tick(40000, 0)), "ap_off");
}

TEST(WifiPolicy, NetworksChangedWhileConnected) {
  WifiPolicy p;
  p.start(kTwo, 0);
  p.connected("Phone", 1000);
  EXPECT_EQ(str(p.networks_changed({{"Phone", 5}, {"Extra", 2}}, 2000)), "");  // still saved
  EXPECT_EQ(str(p.networks_changed({{"Home", 1}}, 3000)), "disconnect,connect:Home");
  p.connected("Home", 4000);
  EXPECT_EQ(str(p.networks_changed({}, 5000)), "disconnect,ap_on");
  EXPECT_EQ(p.state(), State::Idle);
}

TEST(WifiPolicy, NetworksChangedWhileConnectingRestarts) {
  WifiPolicy p;
  p.start(kTwo, 0);
  EXPECT_EQ(str(p.networks_changed({{"New", 9}, {"Phone", 5}}, 2000)), "disconnect,connect:New");
  EXPECT_EQ(p.ssid(), "New");
}
