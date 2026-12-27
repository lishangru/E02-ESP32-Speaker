#pragma once

/* One bounded measurement, called by the monitor rather than the audio task.
 * Counts the MCU pad input; does not verify wiring or the waveform at the amp. */
void clock_probe_measure(void);
