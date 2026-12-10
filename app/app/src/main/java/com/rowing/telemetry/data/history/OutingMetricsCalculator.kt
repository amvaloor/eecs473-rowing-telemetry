package com.rowing.telemetry.data.history

import com.rowing.telemetry.data.telemetry.StrokeDetector

data class OutingSummaryMetrics(
    val durationMillis: Long,
    val distanceMeters: Float,
    val peakForce: Float,
    val avgSplitSecPer500m: Float?,
    val avgSPM: Float?,
    val avgCatchAngle: Float?,
    val avgReleaseAngle: Float?
)

object OutingMetricsCalculator {

    fun calculate(
        samples: List<OutingSampleEntity>,
        startTimeMillis: Long,
        endTimeMillis: Long,
        totalDistanceMeters: Float
    ): OutingSummaryMetrics {
        val durationMillis = (endTimeMillis - startTimeMillis).coerceAtLeast(0L)
        val distanceMeters = totalDistanceMeters.coerceAtLeast(0f)

        if (samples.isEmpty()) {
            return OutingSummaryMetrics(
                durationMillis = durationMillis,
                distanceMeters = distanceMeters,
                peakForce = 0f,
                avgSplitSecPer500m = computeSplitSecPer500m(durationMillis, distanceMeters),
                avgSPM = null,
                avgCatchAngle = null,
                avgReleaseAngle = null
            )
        }

        val sorted = samples.sortedBy { it.timestampMillis }
        val peakForce = sorted.maxOf { it.force }
        val splitSecPer500m = computeSplitSecPer500m(durationMillis, distanceMeters)

        val catchAngles = mutableListOf<Float>()
        val releaseAngles = mutableListOf<Float>()
        val catchTimestamps = mutableListOf<Long>()

        // Same drive/recovery detection as the live force curve.
        val detector = StrokeDetector()
        for (sample in sorted) {
            when (val event = detector.add(sample.angle, sample.force, sample.timestampMillis)) {
                is StrokeDetector.Event.DriveStarted -> {
                    val catchPoint = event.points.first()
                    catchAngles.add(catchPoint.angle)
                    catchTimestamps.add(catchPoint.timeMs)
                }
                is StrokeDetector.Event.StrokeEnded -> releaseAngles.add(event.releaseAngle)
                else -> {}
            }
        }

        val avgCatchAngle = catchAngles.takeIf { it.isNotEmpty() }?.average()?.toFloat()
        val avgReleaseAngle = releaseAngles.takeIf { it.isNotEmpty() }?.average()?.toFloat()

        val avgSpm = computeAvgSpm(
            catchTimestamps = catchTimestamps,
            fallbackDurationMillis = durationMillis
        )

        return OutingSummaryMetrics(
            durationMillis = durationMillis,
            distanceMeters = distanceMeters,
            peakForce = peakForce,
            avgSplitSecPer500m = splitSecPer500m,
            avgSPM = avgSpm,
            avgCatchAngle = avgCatchAngle,
            avgReleaseAngle = avgReleaseAngle
        )
    }

    private fun computeSplitSecPer500m(durationMillis: Long, distanceMeters: Float): Float? {
        if (durationMillis <= 0L || distanceMeters <= 0f) return null
        val durationSeconds = durationMillis / 1000f
        val fiveHundredMeterUnits = distanceMeters / 500f
        return durationSeconds / fiveHundredMeterUnits
    }

    private fun computeAvgSpm(catchTimestamps: List<Long>, fallbackDurationMillis: Long): Float? {
        if (catchTimestamps.size < 2) return null
        val spanMillis = catchTimestamps.last() - catchTimestamps.first()
        val effectiveMillis = if (spanMillis > 0L) spanMillis else fallbackDurationMillis
        if (effectiveMillis <= 0L) return null
        val strokes = catchTimestamps.size - 1
        val minutes = effectiveMillis / 60_000f
        return strokes / minutes
    }
}