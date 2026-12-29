// Takeover logic and temperature conversions. No dependency on ESPHome.
// Time in ms from a 32-bit counter; differences are computed modulo 2^32.
#pragma once

#include <cmath>
#include <cstdint>
#include <optional>

namespace vevor {

// DP 2.
enum Mode { ON = 0, OFF = 1, TIMER = 2, AUTO = 3, ALARM = 4 };

enum class Phase : uint8_t { IDLE, TAKEOVER, RESTORING };
enum class EndReason : uint8_t { NONE, HA, CONNECTION_LOST };

// State of the “Takeover end reason” entity; “-” = a takeover is running or none has ended since boot.
inline const char *end_reason_text(EndReason reason) {
  switch (reason) {
    case EndReason::HA:
      return "HA";
    case EndReason::CONNECTION_LOST:
      return "connection lost";
    default:
      return "-";
  }
}

// mode = DP 2, speed = target speed (DP 102).
struct State {
  int mode;
  int speed;
  bool operator==(const State &) const = default;
};

// What has to be kept in persistent memory; mode and speed from before the takeover.
struct Persisted {
  Phase phase;
  uint8_t mode;
  uint8_t speed;
  bool operator==(const Persisted &) const = default;
};

// Persisted as a single number: ESPHome globals will not take a custom type,
// because they declare variables before the headers from `includes`.
inline uint32_t pack(Persisted t) {
  return static_cast<uint32_t>(t.phase) | uint32_t(t.mode) << 8 | uint32_t(t.speed) << 16;
}
inline Persisted unpack(uint32_t u) {
  return {static_cast<Phase>(u & 0xFF), static_cast<uint8_t>(u >> 8), static_cast<uint8_t>(u >> 16)};
}

// Temperatures. A controller with the screen in °C (DP 115 = 1) reports limits as °F + 18
// and they have to be written the same way (measured).
inline constexpr int CELSIUS_OFFSET = 18;

// °F -> tenths of °C.
inline int temp_to_c10(int f) { return static_cast<int>(std::lround((f - 32) * 50.0 / 9.0)); }

inline int limit_to_c(int report_f, bool screen_c) {
  int f = report_f - (screen_c ? CELSIUS_OFFSET : 0);
  return static_cast<int>(std::lround((f - 32) * 5.0 / 9.0));
}

// nullopt = the write cannot be done; does not occur with the measured rule.
inline std::optional<int> limit_to_write(int c, bool screen_c) {
  int f = static_cast<int>(std::lround(c * 9.0 / 5.0 + 32));
  return f + (screen_c ? CELSIUS_OFFSET : 0);
}

class Takeover {
 public:
  // target = mode and target speed, current = current speed (DP 103), alarm = DP 105 != 0.
  // The goal is the current speed, but during an alarm the target speed: the alarm has ramped the
  // current one to 10, and that would stay in DP 102 after the alarm clears.
  // false = no data from the controller, nothing changes.
  bool start(std::optional<State> target, std::optional<int> current, uint32_t /*now*/, bool alarm = false) {
    if (!target || !current) return false;
    // During takeover and restoring the originally saved values are kept.
    if (phase_ == Phase::IDLE) {
      saved_ = {target->mode == ALARM ? AUTO : target->mode, clamp_speed(target->speed)};
    }
    phase_ = Phase::TAKEOVER;
    reason_ = EndReason::NONE;
    goal_ = clamp_speed(alarm ? target->speed : *current);
    send_ = true;
    no_ha_since_.reset();
    mismatch_since_.reset();
    return true;
  }

  // Ignored outside a takeover.
  void set_speed(int speed) {
    if (phase_ != Phase::TAKEOVER) return;
    goal_ = clamp_speed(speed);
    send_ = true;
  }

  // Mode selected in HA.
  void select_mode(int mode) {
    if (phase_ == Phase::TAKEOVER) {
      if (mode == ON) return;
      saved_.mode = mode;
      stop(EndReason::HA);
    } else if (phase_ == Phase::RESTORING) {
      saved_.mode = mode;
      send_ = true;
    }
  }

  void stop(EndReason reason) {
    if (phase_ != Phase::TAKEOVER) return;
    phase_ = Phase::RESTORING;
    reason_ = reason;
    send_ = true;
  }

  // After an ESP restart. The first reported target speed becomes the takeover goal.
  void resume(Persisted t, uint32_t now) {
    phase_ = t.phase;
    saved_ = {t.mode, t.speed};
    reason_ = EndReason::NONE;
    goal_.reset();
    send_ = phase_ == Phase::RESTORING;
    no_ha_since_ = now;
    mismatch_since_.reset();
  }

  // Call every 1 s. A value = send DP 102 (speed), then DP 2 (mode).
  std::optional<State> step(uint32_t now, bool ha, std::optional<State> reported) {
    if (phase_ == Phase::TAKEOVER) {
      if (ha) {
        no_ha_since_.reset();
      } else if (!no_ha_since_) {
        no_ha_since_ = now;
      } else if (uint32_t(now - *no_ha_since_) >= NO_HA_LIMIT) {
        stop(EndReason::CONNECTION_LOST);
      }
    }
    if (phase_ == Phase::IDLE || !reported) return std::nullopt;
    return phase_ == Phase::TAKEOVER ? enforce(now, *reported) : restore(now, *reported);
  }

  Phase phase() const { return phase_; }
  Persisted persisted() const {
    return {phase_, static_cast<uint8_t>(saved_.mode), static_cast<uint8_t>(saved_.speed)};
  }
  EndReason reason() const { return reason_; }

 private:
  static constexpr uint32_t NO_HA_LIMIT = 300000;
  static constexpr uint32_t RESEND_DELAY = 5000;
  static constexpr uint32_t RESTORE_PERIOD = 10000;

  static int clamp_speed(int speed) { return speed < 0 ? 0 : speed > 10 ? 10 : speed; }

  std::optional<State> enforce(uint32_t now, State reported) {
    if (!goal_) goal_ = clamp_speed(reported.speed);
    const State goal{ON, *goal_};
    if (send_) {
      send_ = false;
      mismatch_since_.reset();
      return goal;
    }
    if (reported == goal) {
      mismatch_since_.reset();
    } else if (!mismatch_since_) {
      mismatch_since_ = now;
    } else if (uint32_t(now - *mismatch_since_) >= RESEND_DELAY) {
      mismatch_since_ = now;
      return goal;
    }
    return std::nullopt;
  }

  // The command goes out at least once before a report can finish restoring:
  // right after start the controller still reports the state from before the takeover.
  std::optional<State> restore(uint32_t now, State reported) {
    if (!send_) {
      if (reported == saved_) {
        phase_ = Phase::IDLE;
        return std::nullopt;
      }
      if (uint32_t(now - sent_at_) < RESTORE_PERIOD) return std::nullopt;
    }
    send_ = false;
    sent_at_ = now;
    return saved_;
  }

  Phase phase_ = Phase::IDLE;
  EndReason reason_ = EndReason::NONE;
  State saved_{AUTO, 0};
  std::optional<int> goal_;
  bool send_ = false;
  std::optional<uint32_t> no_ha_since_;
  std::optional<uint32_t> mismatch_since_;
  uint32_t sent_at_ = 0;
};

// Tells a mode change on the panel from a change commanded by the ESP.
class ModeChange {
 public:
  void commanded(int mode, uint32_t now) {
    if (known(mode)) commanded_[mode] = now;
  }

  // Call on every DP 2 report.
  bool from_panel(int mode, uint32_t now) {
    const bool changed = last_ && *last_ != mode;
    last_ = mode;
    if (!changed) return false;
    if (!known(mode) || !commanded_[mode]) return true;
    const bool ours = uint32_t(now - *commanded_[mode]) <= REPORT_TIME;
    commanded_[mode].reset();
    return !ours;
  }

 private:
  static constexpr uint32_t REPORT_TIME = 2000;
  static bool known(int mode) { return mode >= ON && mode <= ALARM; }

  std::optional<int> last_;
  std::optional<uint32_t> commanded_[ALARM + 1];
};

}  // namespace vevor
