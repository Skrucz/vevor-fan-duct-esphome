#include <string_view>
#include <cstdio>
#include <optional>

#include "takeover.h"

using namespace vevor;

static int failures = 0;
#define CHECK(...)                                                   \
  do {                                                               \
    if (!(__VA_ARGS__)) {                                            \
      std::printf("%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__);  \
      failures++;                                                    \
    }                                                                \
  } while (0)

using S = std::optional<State>;

static constexpr State AUTO4{AUTO, 4};

// Takeover from {AUTO,4}, first command already sent, the controller reported {ON,2}.
static Takeover taken_over(uint32_t t0 = 0) {
  Takeover p;
  p.start(AUTO4, 2, t0);
  p.step(t0, true, AUTO4);
  return p;
}

static void temperatures() {
  CHECK(temp_to_c10(73) == 228);
  CHECK(temp_to_c10(32) == 0);
  CHECK(temp_to_c10(16) == -89);
  CHECK(temp_to_c10(212) == 1000);
  CHECK(limit_to_c(109, true) == 33);
  CHECK(limit_to_c(77, true) == 15);
  CHECK(limit_to_c(129, true) == 44);
  CHECK(limit_to_c(59, true) == 5);
  CHECK(limit_to_c(91, false) == 33);
  CHECK(limit_to_c(90, false) == 32);
  CHECK(limit_to_c(60, false) == 16);
  CHECK(limit_to_c(16, false) == -9);
  CHECK(limit_to_c(34, true) == -9);
}

static void limit_write() {
  CHECK(limit_to_write(33, false) == 91);
  CHECK(limit_to_write(15, false) == 59);
  CHECK(limit_to_write(33, true) == 109);
  CHECK(limit_to_write(15, true) == 77);
  CHECK(limit_to_write(-9, false) == 16);
  CHECK(limit_to_write(100, false) == 212);
  CHECK(limit_to_write(-9, true) == 34);
  for (int c = -9; c <= 100; c++) {
    for (bool screen_c : {false, true}) {
      auto f = limit_to_write(c, screen_c);
      CHECK(f && limit_to_c(*f, screen_c) == c);
    }
  }
}

static void takeover_start() {
  Takeover p;
  CHECK(p.phase() == Phase::IDLE);
  CHECK(p.start(AUTO4, 2, 0));
  CHECK(p.step(0, true, AUTO4) == S{{ON, 2}});
  CHECK(p.persisted() == Persisted{Phase::TAKEOVER, AUTO, 4});
  CHECK(p.reason() == EndReason::NONE);
}

static void no_state() {
  Takeover p;
  CHECK(!p.start(std::nullopt, 2, 0));
  CHECK(!p.start(AUTO4, std::nullopt, 0));
  CHECK(p.phase() == Phase::IDLE);
  p.set_speed(5);
  CHECK(p.step(0, true, AUTO4) == std::nullopt);
  CHECK(p.phase() == Phase::IDLE);
}

static void alarm() {
  Takeover p;
  CHECK(p.start(State{ALARM, 4}, 0, 0));
  CHECK(p.persisted() == Persisted{Phase::TAKEOVER, AUTO, 4});
}

// During an alarm the current speed ramps to 10; the takeover starts from the target speed instead.
static void start_during_alarm() {
  Takeover p;
  CHECK(p.start(State{ON, 2}, 10, 0, true));
  CHECK(p.step(0, true, State{ON, 2}) == S{{ON, 2}});
  CHECK(p.persisted() == Persisted{Phase::TAKEOVER, ON, 2});
  // Without an alarm the current speed is the goal.
  Takeover q;
  CHECK(q.start(State{ON, 2}, 7, 0, false));
  CHECK(q.step(0, true, State{ON, 2}) == S{{ON, 7}});
}

static void speed_from_ha() {
  auto p = taken_over();
  p.set_speed(7);
  CHECK(p.step(1000, true, State{ON, 2}) == S{{ON, 7}});
  p.set_speed(12);
  CHECK(p.step(2000, true, State{ON, 7}) == S{{ON, 10}});
  p.set_speed(-1);
  CHECK(p.step(3000, true, State{ON, 10}) == S{{ON, 0}});

  // The automation writes the speed right after turning on, before the first step.
  Takeover q;
  q.start(AUTO4, 2, 0);
  q.set_speed(7);
  CHECK(q.step(0, true, AUTO4) == S{{ON, 7}});
}

static void ha_wins(uint32_t t0) {
  auto p = taken_over(t0);
  p.set_speed(7);
  CHECK(p.step(t0 + 1000, true, State{ON, 2}) == S{{ON, 7}});
  CHECK(p.step(t0 + 2000, true, State{ON, 7}) == std::nullopt);
  uint32_t t = t0 + 3000;
  for (int s = 0; s < 5; s++) CHECK(p.step(t + s * 1000, true, State{OFF, 7}) == std::nullopt);
  CHECK(p.step(t + 5000, true, State{OFF, 7}) == S{{ON, 7}});
  for (int s = 6; s < 10; s++) CHECK(p.step(t + s * 1000, true, State{OFF, 7}) == std::nullopt);
  CHECK(p.step(t + 10000, true, State{OFF, 7}) == S{{ON, 7}});
  // A matching state resets the counter.
  CHECK(p.step(t + 13000, true, State{ON, 7}) == std::nullopt);
  CHECK(p.step(t + 16000, true, State{ON, 3}) == std::nullopt);
  CHECK(p.step(t + 20000, true, State{ON, 3}) == std::nullopt);
  CHECK(p.step(t + 21000, true, State{ON, 3}) == S{{ON, 7}});
}

static void stop_restores() {
  auto p = taken_over();
  p.stop(EndReason::HA);
  CHECK(p.phase() == Phase::RESTORING);
  CHECK(p.reason() == EndReason::HA);
  CHECK(p.step(1000, true, State{ON, 2}) == S{AUTO4});
  for (int s = 2; s < 11; s++) CHECK(p.step(s * 1000, true, State{ON, 2}) == std::nullopt);
  CHECK(p.step(11000, true, State{ON, 2}) == S{AUTO4});
  CHECK(p.step(12000, true, AUTO4) == std::nullopt);
  CHECK(p.phase() == Phase::IDLE);
  CHECK(p.step(30000, true, State{ON, 2}) == std::nullopt);
  CHECK(p.reason() == EndReason::HA);
}

// Turning off before the controller reported the takeover: an old report does not finish restoring.
static void stop_before_report() {
  auto p = taken_over();
  p.stop(EndReason::HA);
  CHECK(p.step(1000, true, AUTO4) == S{AUTO4});
  CHECK(p.phase() == Phase::RESTORING);
}

static void stop_when_idle() {
  Takeover p;
  p.stop(EndReason::HA);
  CHECK(p.phase() == Phase::IDLE);
  CHECK(p.reason() == EndReason::NONE);
}

static void no_ha(uint32_t t0) {
  auto p = taken_over(t0);
  uint32_t t = t0 + 1000;
  for (int s = 0; s < 300; s++) p.step(t + s * 1000, false, State{ON, 2});
  CHECK(p.phase() == Phase::TAKEOVER);
  CHECK(p.step(t + 300000, false, State{ON, 2}) == S{AUTO4});
  CHECK(p.phase() == Phase::RESTORING);
  CHECK(p.reason() == EndReason::CONNECTION_LOST);

  // HA at 200 s resets the counter.
  auto q = taken_over(t0);
  for (int s = 0; s < 200; s++) q.step(t + s * 1000, false, State{ON, 2});
  q.step(t + 200000, true, State{ON, 2});
  for (int s = 201; s < 501; s++) q.step(t + s * 1000, false, State{ON, 2});
  CHECK(q.phase() == Phase::TAKEOVER);
  q.step(t + 501000, false, State{ON, 2});
  CHECK(q.phase() == Phase::RESTORING);
}

static void start_again() {
  auto p = taken_over();
  p.stop(EndReason::HA);
  p.step(1000, true, State{ON, 7});
  CHECK(p.start(State{ON, 7}, 7, 2000));
  CHECK(p.persisted() == Persisted{Phase::TAKEOVER, AUTO, 4});
  CHECK(p.reason() == EndReason::NONE);
  CHECK(p.step(2000, true, State{ON, 7}) == S{{ON, 7}});
  // Also start again during a takeover.
  CHECK(p.start(State{ON, 7}, 7, 3000));
  CHECK(p.persisted() == Persisted{Phase::TAKEOVER, AUTO, 4});
}

static void mode_selection() {
  auto p = taken_over();
  p.select_mode(ON);
  CHECK(p.phase() == Phase::TAKEOVER);
  CHECK(p.step(1000, true, State{ON, 2}) == std::nullopt);
  p.select_mode(OFF);
  CHECK(p.phase() == Phase::RESTORING);
  CHECK(p.reason() == EndReason::HA);
  CHECK(p.step(2000, true, State{ON, 2}) == S{{OFF, 4}});
  // Another selection while restoring replaces the mode, otherwise the ESP would revert it.
  p.select_mode(TIMER);
  CHECK(p.step(3000, true, State{OFF, 4}) == S{{TIMER, 4}});
  CHECK(p.step(4000, true, State{TIMER, 4}) == std::nullopt);
  CHECK(p.phase() == Phase::IDLE);
  p.select_mode(OFF);
  CHECK(p.phase() == Phase::IDLE);
}

static void restart() {
  Takeover p;
  p.resume({Phase::TAKEOVER, AUTO, 4}, 0);
  CHECK(p.phase() == Phase::TAKEOVER);
  CHECK(p.step(0, true, std::nullopt) == std::nullopt);
  CHECK(p.step(1000, true, State{ON, 7}) == std::nullopt);
  CHECK(p.step(2000, true, State{OFF, 7}) == std::nullopt);
  CHECK(p.step(7000, true, State{OFF, 7}) == S{{ON, 7}});

  // Speed from HA set before the first report is not overwritten by the report.
  Takeover h;
  h.resume({Phase::TAKEOVER, AUTO, 4}, 0);
  h.set_speed(3);
  CHECK(h.step(1000, true, State{ON, 7}) == S{{ON, 3}});

  Takeover q;
  q.resume({Phase::RESTORING, AUTO, 4}, 0);
  CHECK(q.step(0, true, std::nullopt) == std::nullopt);
  CHECK(q.phase() == Phase::RESTORING);
  CHECK(q.step(1000, true, State{ON, 7}) == S{AUTO4});

  // The 5-minute limit runs from resume, also without a report from the controller.
  Takeover r;
  r.resume({Phase::TAKEOVER, AUTO, 4}, 0);
  r.step(299000, false, std::nullopt);
  CHECK(r.phase() == Phase::TAKEOVER);
  r.step(300000, false, std::nullopt);
  CHECK(r.phase() == Phase::RESTORING);

  Takeover w;
  w.resume({Phase::IDLE, AUTO, 4}, 0);
  CHECK(w.step(0, false, State{ON, 7}) == std::nullopt);
  CHECK(w.phase() == Phase::IDLE);
}

static void panel_change() {
  ModeChange z;
  CHECK(!z.from_panel(AUTO, 0));
  z.commanded(ON, 1000);
  CHECK(!z.from_panel(ON, 3000));
  CHECK(z.from_panel(OFF, 4000));
  CHECK(!z.from_panel(OFF, 5000));
  z.commanded(ON, 6000);
  CHECK(z.from_panel(ON, 8001));
  // Two commands before the reports.
  z.commanded(AUTO, 9000);
  z.commanded(OFF, 9100);
  CHECK(!z.from_panel(AUTO, 9200));
  CHECK(!z.from_panel(OFF, 9300));
  // A used-up command does not hide a later panel change.
  CHECK(z.from_panel(AUTO, 9400));
  // Counter overflow.
  z.commanded(TIMER, 0xFFFFFF00);
  CHECK(!z.from_panel(TIMER, 0x100));
}

static void end_reason_texts() {
  CHECK(std::string_view(end_reason_text(EndReason::HA)) == "HA");
  CHECK(std::string_view(end_reason_text(EndReason::CONNECTION_LOST)) == "connection lost");
  CHECK(std::string_view(end_reason_text(EndReason::NONE)) == "-");
}

static void persisted_packing() {
  // 0 = fresh memory.
  CHECK((unpack(0) == Persisted{Phase::IDLE, 0, 0}));
  for (Phase f : {Phase::IDLE, Phase::TAKEOVER, Phase::RESTORING}) {
    const Persisted t{f, AUTO, 10};
    CHECK(unpack(pack(t)) == t);
  }
}

int main() {
  end_reason_texts();
  persisted_packing();
  temperatures();
  limit_write();
  takeover_start();
  no_state();
  alarm();
  start_during_alarm();
  speed_from_ha();
  ha_wins(0);
  ha_wins(0xFFFFF000);
  stop_restores();
  stop_before_report();
  stop_when_idle();
  no_ha(0);
  no_ha(0xFFFFF000);
  start_again();
  mode_selection();
  restart();
  panel_change();
  if (failures) {
    std::printf("FAILURES: %d\n", failures);
    return 1;
  }
  std::printf("OK\n");
}
