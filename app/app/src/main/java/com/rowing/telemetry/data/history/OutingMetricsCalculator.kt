package com.rowing.telemetry.data.history

import kotlin.math.abs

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
        totalDistanceMeters: Float,
        minAngleDelta: Float = 4f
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

        // Track alternating local extrema (catch = trough before rising, release = peak before falling)
        var candidateAngle = sorted.first().angle
        var candidateTime = sorted.first().timestampMillis
        var trend: Int = 0 // 0 = undecided, 1 = rising toward release, -1 = falling toward catch

        for (i in 1 until sorted.size) {
            val currentAngle = sorted[i].angle
            val currentTime = sorted[i].timestampMillis

            when (trend) {
                0 -> {
                    val diff = currentAngle - candidateAngle
                    if (abs(diff) >= minAngleDelta) {
                        trend = if (diff > 0f) 1 else -1
                        if (trend == 1) {
                            // Started rising from initial low -> treat start/trough as catch
                            catchAngles.add(candidateAngle)
                            catchTimestamps.add(candidateTime)
                        }
                    }
                }
                1 -> {
                    // Moving toward release (peak)
                    if (currentAngle >= candidateAngle) {
                        candidateAngle = currentAngle
                        candidateTime = currentTime
                    } else if (candidateAngle - currentAngle >= minAngleDelta) {
                        // Confirmed release peak
                        releaseAngles.add(candidateAngle)
                        candidateAngle = currentAngle
                        candidateTime = currentTime
                        trend = -1
                    }
                }
                -1 -> {
                    // Moving toward catch (trough)
                    if (currentAngle <= candidateAngle) {
                        candidateAngle = currentAngle
                        candidateTime = currentTime
                    } else if (currentAngle - candidateAngle >= minAngleDelta) {
                        // Confirmed catch trough
                        catchAngles.add(candidateAngle)
                        catchTimestamps.add(candidateTime)
                        candidateAngle = currentAngle
                        candidateTime = currentTime
                        trend = 1
                    }
                }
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