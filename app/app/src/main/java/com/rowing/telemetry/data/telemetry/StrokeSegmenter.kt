package com.rowing.telemetry.data.telemetry

/** Angle (deg) the oar must reverse past its last extreme to change phase. */
const val STROKE_HYSTERESIS_DEG = 2f

/** A drive must sweep at least this far (deg) from the catch to count. */
const val MIN_STROKE_SWEEP_DEG = 10f

/** A drive must last at least this long (ms) from the catch to count. */
const val MIN_DRIVE_DURATION_MS = 300L

/** Blade force (lbs) needed to start a drive. 0 turns the force gate off. */
const val DRIVE_MIN_FORCE_LBS = 0f

/** Weight of the newest angle in the smoothing average (1 = no smoothing). */
const val ANGLE_SMOOTHING_ALPHA = 0.5f

/** One telemetry sample. [angle] is the smoothed angle. */
data class StrokeSample(val angle: Float, val force: Float, val timeMs: Long)

/**
 * Drive/recovery state machine for one rower's oar angle.
 *
 * - Angles are smoothed first (EMA, [smoothingAlpha]).
 * - Recovery: tracks the lowest angle (the catch) and ignores wiggles. Nothing
 *   is plotted, so the last drive's curve stays on screen.
 * - A drive starts once the angle rises [hysteresisDeg] above the catch (and
 *   force >= [minDriveForce]). It's only confirmed, and plotted from the catch,
 *   once it has swept [minSweepDeg] and lasted [minDriveMs]. A drive that
 *   reverses before that is treated as recovery wiggle.
 * - The drive ends when the angle falls [hysteresisDeg] below its peak (the
 *   release), which emits [Event.StrokeEnded].
 */
class StrokeDetector(
    private val hysteresisDeg: Float = STROKE_HYSTERESIS_DEG,
    private val minSweepDeg: Float = MIN_STROKE_SWEEP_DEG,
    private val minDriveMs: Long = MIN_DRIVE_DURATION_MS,
    private val minDriveForce: Float = DRIVE_MIN_FORCE_LBS,
    private val smoothingAlpha: Float = ANGLE_SMOOTHING_ALPHA,
) {
    sealed interface Event {
        /** A new drive was confirmed: replace the curve with [points] (catch first). */
        data class DriveStarted(val points: List<StrokeSample>) : Event

        /** Add [point] to the current drive's curve. */
        data class DrivePoint(val point: StrokeSample) : Event

        /** The drive finished at the release. */
        data class StrokeEnded(
            val catchAngle: Float,
            val catchTimeMs: Long,
            val releaseAngle: Float,
            val releaseTimeMs: Long,
        ) : Event
    }

    private enum class Phase { RECOVERY, CANDIDATE_DRIVE, DRIVE }

    private var phase = Phase.RECOVERY
    private var smoothed: Float? = null

    private var catchAngle = 0f
    private var catchTimeMs = 0L
    private var peakAngle = 0f
    private var peakTimeMs = 0L

    // Points since the catch, held back until the drive is confirmed.
    private val pending = ArrayList<StrokeSample>()

    fun reset() {
        phase = Phase.RECOVERY
        smoothed = null
        pending.clear()
    }

    /** Feed one sample. Returns what the caller should do with it, if anything. */
    fun add(rawAngle: Float, force: Float, timeMs: Long): Event? {
        if (!rawAngle.isFinite()) return null
        val prev = smoothed
        val angle = if (prev == null) rawAngle else prev + smoothingAlpha * (rawAngle - prev)
        smoothed = angle
        val p = StrokeSample(angle, force, timeMs)

        when (phase) {
            Phase.RECOVERY -> {
                if (pending.isEmpty() || angle < catchAngle) {
                    startRecoveryAt(p)
                    return null
                }
                pending.add(p)
                if (angle >= catchAngle + hysteresisDeg && force >= minDriveForce) {
                    phase = Phase.CANDIDATE_DRIVE
                    peakAngle = angle
                    peakTimeMs = timeMs
                    return confirmIfReady(timeMs)
                }
                return null
            }

            Phase.CANDIDATE_DRIVE -> {
                pending.add(p)
                if (angle > peakAngle) {
                    peakAngle = angle
                    peakTimeMs = timeMs
                } else if (angle <= peakAngle - hysteresisDeg) {
                    // Too small or too short: just a wiggle in the recovery.
                    phase = Phase.RECOVERY
                    if (angle < catchAngle) startRecoveryAt(p)
                    return null
                }
                return confirmIfReady(timeMs)
            }

            Phase.DRIVE -> {
                if (angle > peakAngle) {
                    peakAngle = angle
                    peakTimeMs = timeMs
                } else if (angle <= peakAngle - hysteresisDeg) {
                    val ended = Event.StrokeEnded(catchAngle, catchTimeMs, peakAngle, peakTimeMs)
                    phase = Phase.RECOVERY
                    startRecoveryAt(p)
                    return ended
                }
                return Event.DrivePoint(p)
            }
        }
    }

    private fun startRecoveryAt(p: StrokeSample) {
        catchAngle = p.angle
        catchTimeMs = p.timeMs
        pending.clear()
        pending.add(p)
    }

    private fun confirmIfReady(timeMs: Long): Event? {
        if (peakAngle - catchAngle < minSweepDeg) return null
        if (timeMs - catchTimeMs < minDriveMs) return null
        phase = Phase.DRIVE
        val points = pending.toList()
        pending.clear()
        return Event.DriveStarted(points)
    }
}

/** One [StrokeDetector] per rower, for the live force curves. Thread-safe. */
class StrokeSegmenter {
    private val detectors = mutableMapOf<Int, StrokeDetector>()

    @Synchronized
    fun reset() {
        detectors.clear()
    }

    @Synchronized
    fun add(rower: Int, angle: Float, force: Float, timeMs: Long): StrokeDetector.Event? =
        detectors.getOrPut(rower) { StrokeDetector() }.add(angle, force, timeMs)
}
