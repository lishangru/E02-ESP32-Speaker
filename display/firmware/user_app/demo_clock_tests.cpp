#include "demo_clock.h"

namespace {
constexpr bool clock_runs_across_midnight() {
    DemoClock clock;
    clock.set_time(23, 59, 100);
    return clock.minute_at(159) == 1439 && clock.minute_at(160) == 0
           && clock.minute_at(225) == 1 && clock.seconds_at(225) % 60 == 5;
}

constexpr bool disabled_alarm_stays_quiet() {
    DemoClock clock;
    clock.set_time(6, 59, 0);
    clock.set_alarm(7, 0, 0);
    return !clock.poll(60) && !clock.ringing;
}

constexpr bool alarm_triggers_once_and_repeats_next_day() {
    DemoClock clock;
    clock.set_time(6, 59, 100);
    clock.set_alarm(7, 0, 100);
    clock.set_enabled(true, 100);
    if (clock.poll(159) || !clock.poll(160) || !clock.ringing || clock.poll(161)) return false;
    clock.stop();
    return !clock.ringing && clock.enabled && !clock.poll(162)
           && !clock.poll(86559) && clock.poll(86560);
}

constexpr bool alarm_handles_midnight_and_delayed_poll() {
    DemoClock clock;
    clock.set_time(23, 59, 0);
    clock.set_alarm(0, 0, 0);
    clock.set_enabled(true, 0);
    if (clock.poll(59) || !clock.poll(67)) return false;
    clock.stop();
    return !clock.poll(68) && clock.poll(86460);
}

constexpr bool saving_clock_reschedules_alarm() {
    DemoClock clock;
    clock.set_alarm(7, 0, 0);
    clock.set_time(6, 59, 0);
    clock.set_enabled(true, 0);
    clock.set_time(7, 30, 10);
    if (clock.poll(10) || clock.poll(84609)) return false;
    return clock.poll(84610);
}

constexpr bool disabling_and_reenabling_reschedules() {
    DemoClock clock;
    clock.set_time(6, 59, 0);
    clock.set_enabled(true, 0);
    clock.set_enabled(false, 30);
    if (clock.poll(60)) return false;
    clock.set_enabled(true, 60);
    return !clock.poll(61) && clock.poll(86460);
}

static_assert(clock_runs_across_midnight(), "Clock must cross midnight and retain seconds");
static_assert(disabled_alarm_stays_quiet(), "Disabled alarm must not ring");
static_assert(alarm_triggers_once_and_repeats_next_day(), "Alarm must ring once per day");
static_assert(alarm_handles_midnight_and_delayed_poll(), "Alarm must survive delayed UI polling");
static_assert(saving_clock_reschedules_alarm(), "Changing clock must reschedule the next alarm");
static_assert(disabling_and_reenabling_reschedules(), "Enabling at the alarm minute schedules tomorrow");
static_assert(step_time_field(23, 1, 24) == 0 && step_time_field(0, -1, 24) == 23,
              "Hour editor must wrap within 0..23");
static_assert(step_time_field(59, 1, 60) == 0 && step_time_field(0, -1, 60) == 59,
              "Minute editor must wrap within 0..59");
}  // namespace
