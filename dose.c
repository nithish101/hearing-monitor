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
