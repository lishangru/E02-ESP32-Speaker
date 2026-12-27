#pragma once

// Local, volatile demo time. uptime_seconds comes from esp_timer; this is not an RTC.
struct DemoClock {
    long long anchor_seconds = 18 * 3600 + 42 * 60;
    long long anchor_uptime = 0;
    int alarm_minute = 7 * 60;
    bool enabled = false;
    bool ringing = false;
    long long next_alarm = 0;

    constexpr long long seconds_at(long long uptime_seconds) const {
        return anchor_seconds + uptime_seconds - anchor_uptime;
    }

    constexpr int minute_at(long long uptime_seconds) const {
        return static_cast<int>(seconds_at(uptime_seconds) / 60 % 1440);
    }

    constexpr void schedule(long long uptime_seconds) {
        const auto now = seconds_at(uptime_seconds);
        next_alarm = now / 86400 * 86400 + alarm_minute * 60;
        if (next_alarm <= now) next_alarm += 86400;
    }

    constexpr void set_time(int hour, int minute, long long uptime_seconds) {
        anchor_seconds = hour * 3600 + minute * 60;
        anchor_uptime = uptime_seconds;
        ringing = false;
        schedule(uptime_seconds);
    }

    constexpr void set_alarm(int hour, int minute, long long uptime_seconds) {
        alarm_minute = hour * 60 + minute;
        schedule(uptime_seconds);
    }

    constexpr void set_enabled(bool value, long long uptime_seconds) {
        enabled = value;
        ringing = false;
        schedule(uptime_seconds);
    }

    constexpr bool poll(long long uptime_seconds) {
        const auto now = seconds_at(uptime_seconds);
        if (!enabled || ringing || now < next_alarm) return false;
        ringing = true;
        next_alarm += ((now - next_alarm) / 86400 + 1) * 86400;
        return true;
    }

    constexpr void stop() { ringing = false; }
};

constexpr int step_time_field(int value, int step, int limit) {
    return (value + step + limit) % limit;
}
