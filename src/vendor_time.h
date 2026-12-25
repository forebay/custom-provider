#ifndef CUSTOM_CONNECTOR_VENDOR_TIME_H
#define CUSTOM_CONNECTOR_VENDOR_TIME_H

/**
 * @file
 * The ways a vendor writes a time or a wait, each read into milliseconds, a time since the Unix epoch. Every reader
 * answers 0, with nothing written, for a text that is not wholly in its form.
 */

/**
 * An HTTP date in the three forms RFC 9110 has every recipient accept, IMF-fixdate, RFC 850's and asctime's, its
 * letters in either case, spaces around it, and UTC written as `GMT`, `UTC`, `+0000` or `-0000`.
 */
int vendor_time_read_http_date(const char *text, double *milliseconds);

/** An RFC 3339 time, a fraction of any length and an offset or `Z` with it. */
int vendor_time_read_rfc3339(const char *text, double *milliseconds);

/** A duration of numbers with their units, `d`, `h`, `m`, `s` or `ms`: OpenAI's `6m0s`, Google's `3.5s`. */
int vendor_time_read_duration(const char *text, double *milliseconds);

/** A number of milliseconds, whole or with a fraction. */
int vendor_time_read_milliseconds(const char *text, double *milliseconds);

/** The first moment, in UTC, of the month after the one `now` is in. */
double vendor_time_next_month(double now);

#endif
