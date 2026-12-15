/*
 * dose.c - Noise dose using the NIOSH recommended exposure limit
 *
 * See dose.h for the model and its source.
 */

#include <math.h>

#include "dose.h"

double dose_allowed_seconds(double db)
{
    /* Written as !(db >= …) so NaN also counts as "not loud enough" */
    if (!(db >= DOSE_THRESHOLD_DB))
        return INFINITY;

    double halvings = (db - DOSE_CRITERION_DB) / DOSE_EXCHANGE_DB;
    return DOSE_CRITERION_SECONDS / pow(2.0, halvings);
}

double dose_add(double dose, double db, double seconds)
{
    if (!(seconds > 0.0))
        return dose;

    double allowed = dose_allowed_seconds(db);
    if (isinf(allowed))
        return dose;

    return dose + seconds / allowed * 100.0;
}

int dose_limit_reached(double dose)
{
    return dose >= 100.0 - DOSE_LIMIT_TOLERANCE;
}

double dose_seconds_left(double dose, double db)
{
    if (dose_limit_reached(dose))
        return 0.0;

    double allowed = dose_allowed_seconds(db);
    if (isinf(allowed))
        return INFINITY;

    /* The fraction of the allowance still unused, spent at this level */
    return (100.0 - dose) / 100.0 * allowed;
}

double dose_interval_seconds(double previous, double now, double nominal)
{
    if (previous < 0.0)
        return nominal;

    double gap = now - previous;
    if (gap < 0.0)
        return 0.0;
    if (gap > 2.0 * nominal)
        return 2.0 * nominal;
    return gap;
}

void level_hold_init(LevelHold *hold)
{
    hold->head = 0;
    hold->count = 0;
}

double level_hold_add(LevelHold *hold, double now, double db)
{
    /* Drop quieter readings from the back: the new one outlasts them */
    while (hold->count > 0) {
        int back = (hold->head + hold->count - 1) % LEVEL_HOLD_CAPACITY;
        if (hold->db[back] > db)
            break;
        hold->count--;
    }
    /* Full only if readings come far faster than once a second */
    if (hold->count == LEVEL_HOLD_CAPACITY) {
        hold->head = (hold->head + 1) % LEVEL_HOLD_CAPACITY;
        hold->count--;
    }
    int slot = (hold->head + hold->count) % LEVEL_HOLD_CAPACITY;
    hold->time[slot] = now;
    hold->db[slot] = db;
    hold->count++;

    /* Drop readings from the front that are too old to count */
    while (hold->count > 1 && !(hold->time[hold->head] > now - LEVEL_HOLD_SECONDS)) {
        hold->head = (hold->head + 1) % LEVEL_HOLD_CAPACITY;
        hold->count--;
    }
    return hold->db[hold->head];
}

double dose_countdown_seconds(double seconds)
{
    if (!(seconds > 0.0) || isinf(seconds))
        return seconds;

    /* The epsilon keeps 3600.0000000001, a summing artefact, at 3600 */
    return fmax(1.0, ceil(seconds - 1e-9));
}

DoseAlert dose_alert(int has_reading, double dose, double time_left)
{
    if (!has_reading)
        return DOSE_ALERT_WAITING;

    double shown = dose_countdown_seconds(time_left);

    /*
     * The time comparisons are written as !(shown >= limit), so a NaN
     * time left, which no current path produces, warns instead of
     * reading as OK.
     */
    if (dose_limit_reached(dose))           return DOSE_ALERT_LIMIT;
    if (dose >= ALERT_DANGER)               return DOSE_ALERT_DANGER;
    if (!(shown >= ALERT_TIME_LEFT_SECONDS)) return DOSE_ALERT_SOON;
    if (dose >= ALERT_WARNING)              return DOSE_ALERT_WARNING;
    if (!(shown >= ALERT_CAUTION_SECONDS))  return DOSE_ALERT_CAUTION;
    return DOSE_ALERT_OK;
}
