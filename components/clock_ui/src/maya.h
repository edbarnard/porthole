// The Maya calendar for a given local date: Long Count, Tzolk'in, Haab' and the Lord of the
// Night, using the Goodman-Martinez-Thompson correlation (Julian Day Number 584283 is the
// Long Count's start, 13.0.0.0.0 4 Ajaw 8 Kumk'u, 11 August 3114 BC in the proleptic
// Gregorian calendar).
#pragma once

#include <stdint.h>

#define MAYA_GMT 584283
#define MAYA_DAY_NAMES 20
#define MAYA_MONTHS 19  // 18 months of 20 days, then Wayeb' of 5

typedef struct {
    int32_t days;         // since the start of the Long Count
    int baktun, katun, tun, winal, kin;
    int tz_number;        // 1..13
    int tz_name;          // 0..19, index into maya_day_name
    int haab_day;         // 0..19 (0 is the month's "seating"); 0..4 in Wayeb'
    int haab_month;       // 0..18, index into maya_month_name (18 = Wayeb')
    int lord;             // 1..9: G1..G9
} maya_date_t;

extern const char *const maya_day_name[MAYA_DAY_NAMES];
extern const char *const maya_month_name[MAYA_MONTHS];

// year, month 1..12, day 1..31 (Gregorian)
void maya_from_gregorian(int year, int month, int day, maya_date_t *out);
