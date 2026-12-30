#include "maya.h"

const char *const maya_day_name[MAYA_DAY_NAMES] = {
    "Imix", "Ik'", "Ak'bal", "K'an", "Chikchan", "Kimi", "Manik'", "Lamat", "Muluk", "Ok",
    "Chuwen", "Eb", "Ben", "Ix", "Men", "Kib", "Kaban", "Etz'nab", "Kawak", "Ajaw",
};

const char *const maya_month_name[MAYA_MONTHS] = {
    "Pop", "Wo", "Sip", "Sots'", "Sek", "Xul", "Yaxk'in", "Mol", "Ch'en", "Yax",
    "Sak", "Keh", "Mak", "K'ank'in", "Muwan", "Pax", "K'ayab", "Kumk'u", "Wayeb'",
};

static int32_t julian_day(int y, int m, int d)
{
    int a = (14 - m) / 12;
    int32_t yy = y + 4800 - a;
    int mm = m + 12 * a - 3;
    return d + (153 * mm + 2) / 5 + 365 * yy + yy / 4 - yy / 100 + yy / 400 - 32045;
}

void maya_from_gregorian(int year, int month, int day, maya_date_t *out)
{
    int32_t n = julian_day(year, month, day) - MAYA_GMT;
    out->days = n;
    int32_t r = n;
    out->baktun = r / 144000;
    r %= 144000;
    out->katun = r / 7200;
    r %= 7200;
    out->tun = r / 360;
    r %= 360;
    out->winal = r / 20;
    out->kin = r % 20;
    // At the start: 4 Ajaw 8 Kumk'u, G9.
    out->tz_number = (int)((n + 3) % 13) + 1;
    out->tz_name = (int)((n + 19) % 20);
    int haab = (int)((n + 17 * 20 + 8) % 365);
    out->haab_month = haab / 20;
    out->haab_day = haab % 20;
    out->lord = (int)((n + 8) % 9) + 1;
}
