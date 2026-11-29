// SPDX-License-Identifier: MIT
#include "admin_core/wifi_policy.hpp"

#include <algorithm>

namespace beachref::admin {

using Kind = WifiAction::Kind;

void WifiPolicy::ensure_ap(std::vector<WifiAction>* out) {
  if (ap_) return;
  ap_ = true;
  out->push_back({Kind::StartAp, ""});
}

void WifiPolicy::attempt(uint64_t now_ms, std::vector<WifiAction>* out) {
  state_ = State::Connecting;
  ssid_ = nets_[index_].ssid;
  attempt_start_ms_ = now_ms;
  out->push_back({Kind::Connect, ssid_});
}

void WifiPolicy::begin_round(uint64_t now_ms, std::vector<WifiAction>* out) {
  ap_stop_at_ms_ = 0;
  if (nets_.empty()) {
    state_ = State::Idle;
    ssid_.clear();
    ensure_ap(out);
    return;
  }
  index_ = 0;
  window_end_ms_ = now_ms + t_.connect_window_ms;
  attempt(now_ms, out);
}

void WifiPolicy::next_attempt(uint64_t now_ms, std::vector<WifiAction>* out) {
  if (nets_.empty()) {
    begin_round(now_ms, out);
    return;
  }
  if (now_ms >= window_end_ms_) ensure_ap(out);
  index_ = (index_ + 1) % nets_.size();
  if (ap_ && index_ == 0) {  // a full pass failed: wait, keep the hotspot calm
    state_ = State::Idle;
    ssid_.clear();
    next_retry_ms_ = now_ms + t_.ap_retry_ms;
    return;
  }
  attempt(now_ms, out);
}

std::vector<WifiAction> WifiPolicy::start(const std::vector<SavedNetwork>& networks, uint64_t now_ms) {
  std::vector<WifiAction> out;
  nets_ = networks;
  begin_round(now_ms, &out);
  return out;
}

std::vector<WifiAction> WifiPolicy::networks_changed(const std::vector<SavedNetwork>& networks,
                                                     uint64_t now_ms) {
  std::vector<WifiAction> out;
  nets_ = networks;
  if (state_ == State::Connected) {
    const bool still_saved = std::any_of(nets_.begin(), nets_.end(),
                                         [this](const SavedNetwork& n) { return n.ssid == ssid_; });
    if (still_saved) return out;
    out.push_back({Kind::Disconnect, ""});
  } else if (state_ == State::Connecting) {
    out.push_back({Kind::Disconnect, ""});  // abandon the old attempt
  }
  begin_round(now_ms, &out);
  return out;
}

std::vector<WifiAction> WifiPolicy::connected(const std::string& ssid, uint64_t now_ms) {
  std::vector<WifiAction> out;
  state_ = State::Connected;
  ssid_ = ssid;
  if (ap_) ap_stop_at_ms_ = now_ms + t_.ap_linger_ms;
  return out;
}

std::vector<WifiAction> WifiPolicy::connect_failed(uint64_t now_ms) {
  std::vector<WifiAction> out;
  if (state_ == State::Connected) {
    begin_round(now_ms, &out);  // link lost: same as boot
  } else if (state_ == State::Connecting) {
    next_attempt(now_ms, &out);
  }
  return out;
}

std::vector<WifiAction> WifiPolicy::tick(uint64_t now_ms, int ap_clients) {
  std::vector<WifiAction> out;
  switch (state_) {
    case State::Connecting:
      if (now_ms - attempt_start_ms_ >= t_.attempt_timeout_ms) {
        out.push_back({Kind::Disconnect, ""});
        next_attempt(now_ms, &out);
      } else if (now_ms >= window_end_ms_) {
        ensure_ap(&out);
      }
      break;
    case State::Idle:
      if (!nets_.empty() && ap_clients == 0 && now_ms >= next_retry_ms_) {
        index_ = 0;
        attempt(now_ms, &out);
      }
      break;
    case State::Connected:
      if (ap_ && ap_stop_at_ms_ != 0 && now_ms >= ap_stop_at_ms_) {
        ap_ = false;
        ap_stop_at_ms_ = 0;
        out.push_back({Kind::StopAp, ""});
      }
      break;
  }
  return out;
}

}  // namespace beachref::admin
