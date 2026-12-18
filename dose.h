/*
 * dose.h - Noise dose using the NIOSH recommended exposure limit
 *
 * NIOSH (Criteria for a Recommended Standard: Occupational Noise
 * Exposure, 1998) allows 85 dBA for 8 hours, and halves the allowed time
 * for every 3 dB above that (the "3 dB exchange rate"):
 *
 *     allowed time T(L) = 8 h / 2^((L - 85) / 3)
 *
 *     85 dB → 8 h     88 dB → 4 h     91 dB → 2 h     100 dB → 15 min
 *
 * Every second spent at level L uses up 1/T(L) of the day's allowance.
 * The dose is the sum of those fractions as a percentage, so 100% means
 * the daily limit has been reached.  Levels below 80 dB are not counted,
 * matching the threshold NIOSH dosimeters integrate from.
 *
 * The 3 dB rule comes from sound energy: +3 dB is twice the energy, so
 * it does the same harm in half the time.
 *
 * These are pure functions with no shared state, so they can be tested
 * directly and called from any thread.
 */

#ifndef DOSE_H
#define DOSE_H

#define DOSE_CRITERION_DB       85.0     /* level allowed for a full day    */
#define DOSE_CRITERION_SECONDS  28800.0  /* 8 hours                         */
#define DOSE_EXCHANGE_DB        3.0      /* +3 dB halves the allowed time   */
#define DOSE_THRESHOLD_DB       80.0     /* quieter levels add no dose      */

/*
 * Alerts compare the noise dose, as a percentage of the daily limit, with
 * these levels.  100% means the limit has been reached.
 */
#define ALERT_WARNING   60.0f   /* dose ≥ 60% → yellow warning   */
#define ALERT_DANGER    80.0f   /* dose ≥ 80% → red danger alert  */

/*
 * The time left at recent levels (the loudest reading of the last
 * LEVEL_HOLD_SECONDS) raises an alert of its own, even while the dose so
 * far is low, so a very loud room is flagged straight away rather than
 * once the dose catches up: under four hours is yellow,
 * under one hour red.  (88 dB allows 4 h and 94 dB allows 1 h.)
 */
#define ALERT_TIME_LEFT_SECONDS    3600.0
#define ALERT_CAUTION_SECONDS      (4.0 * 3600.0)

/*
 * DoseAlert - how serious the current state is
 *
 * The dashboard's status line, its row colours and the Pi's LEDs all
 * come from dose_alert(), so they cannot disagree.  Listed from least to
 * most serious; the colour is what the status line and LEDs show.
 */
typedef enum {
    DOSE_ALERT_WAITING,     /* no reading yet                 → off    */
    DOSE_ALERT_OK,          /* low dose, ≥ 4 h left           → green  */
    DOSE_ALERT_CAUTION,     /* < 4 h left at recent levels    → yellow */
    DOSE_ALERT_WARNING,     /* dose ≥ 60%                     → yellow */
    DOSE_ALERT_SOON,        /* < 1 h left at recent levels    → red    */
    DOSE_ALERT_DANGER,      /* dose ≥ 80%                     → red    */
    DOSE_ALERT_LIMIT        /* dose_limit_reached()           → red + buzzer */
} DoseAlert;

/*
 * dose_allowed_seconds - how long a level can last before the dose
 *                        reaches 100%
 *
 * @param db  Sound level in dB
 * @return    Seconds, or INFINITY below DOSE_THRESHOLD_DB (or for NaN)
 */
double dose_allowed_seconds(double db);

/*
 * dose_add - add the dose from `seconds` spent at `db`
 *
 * @param dose     Dose so far, in percent (may already exceed 100)
 * @param db       Sound level during the interval
 * @param seconds  Length of the interval; negative values add nothing
 * @return         New dose in percent
 */
double dose_add(double dose, double db, double seconds);

/*
 * dose_limit_reached - whether the dose has reached the daily limit
 *
 * Adding a day's allowance one second at a time lands a hair under 100
 * (an hour at 94 dB sums to 99.999999999993), so a dose within
 * DOSE_LIMIT_TOLERANCE of 100% counts as reached.  Every check of the
 * limit (status, time left, LEDs) uses this, so they always agree.
 */
#define DOSE_LIMIT_TOLERANCE  1e-9
int dose_limit_reached(double dose);

/*
 * dose_seconds_left - time until the dose reaches 100% if `db` persists
 *
 * @return  0 once dose_limit_reached(), INFINITY when `db` is
 *          below DOSE_THRESHOLD_DB (the dose would never grow)
 */
double dose_seconds_left(double dose, double db);

/*
 * The time left is worked out from the loudest reading of the last
 * LEVEL_HOLD_SECONDS, not from the latest one.  A louder reading counts
 * at once; a quieter one counts only after the loud moment is that old.
 * Noise that swings by a few dB every second then gives a steady time
 * left, status and LED instead of one that changes tier every second.
 */
#define LEVEL_HOLD_SECONDS      30.0
#define LEVEL_HOLD_CAPACITY     64      /* readings come once a second */

/*
 * LevelHold - the loudest reading of the last LEVEL_HOLD_SECONDS
 *
 * A queue of readings whose levels fall from front to back: a reading
 * that a louder, newer one outlasts can never be the loudest again, so
 * it is dropped.  Each reading is added and removed once.
 */
typedef struct {
    double time[LEVEL_HOLD_CAPACITY];
    double db[LEVEL_HOLD_CAPACITY];
    int    head;                        /* index of the front */
    int    count;
} LevelHold;

void level_hold_init(LevelHold *hold);

/*
 * level_hold_add - add a reading and return the loudest level of the
 *                  readings newer than `now` - LEVEL_HOLD_SECONDS
 *
 * @param now  Time of this reading (seconds, monotonic, not decreasing)
 * @param db   This reading's level
 */
double level_hold_add(LevelHold *hold, double now, double db);

/*
 * dose_interval_seconds - how long a reading should count for
 *
 * Readings are nominally `nominal` seconds apart, but the real spacing
 * drifts (capture time, scheduling).  Using the measured gap keeps the
 * dose honest; capping it at twice the nominal interval stops a stalled
 * microphone from charging minutes of exposure to one old reading.
 *
 * @param previous  Time of the previous reading (seconds, monotonic),
 *                  or a negative value if this is the first reading
 * @param now       Time of this reading
 * @param nominal   Expected spacing between readings
 * @return          Seconds in [0, 2 × nominal]
 */
double dose_interval_seconds(double previous, double now, double nominal);

/*
 * dose_countdown_seconds - the time left as a countdown shows it
 *
 * Rounded up to whole seconds, and never below 1 s while time remains,
 * so a countdown reads "1s" until it has really run out.  Alerts compare
 * this rounded value, so the first frame under an hour never reads
 * "1h 0m 0s".  Zero, negative, NaN and INFINITY pass through unchanged.
 */
double dose_countdown_seconds(double seconds);

/*
 * dose_alert - the alert for a dose and the time left at recent levels
 *
 * The most serious tier that applies wins, in the order of DoseAlert.
 *
 * @param has_reading  0 until the first reading has been processed
 * @param dose         Noise dose in percent
 * @param time_left    Seconds to the limit at recent levels, as
 *                     dose_seconds_left() gives it for the loudest
 *                     reading of the last LEVEL_HOLD_SECONDS
 */
DoseAlert dose_alert(int has_reading, double dose, double time_left);

#endif /* DOSE_H */
