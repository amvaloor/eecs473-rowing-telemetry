package com.rowing.telemetry.data.history

import androidx.room.Entity
import androidx.room.ForeignKey
import androidx.room.Index
import androidx.room.PrimaryKey

@Entity(tableName = "outings")
data class OutingEntity(
    @PrimaryKey(autoGenerate = true) val id: Long = 0,
    val startTimeMillis: Long,
    val endTimeMillis: Long,
    val durationMillis: Long,
    val distanceMeters: Float,
    val peakForce: Float,
    val avgSplitSecPer500m: Float?,
    val avgSPM: Float?,
    val avgCatchAngle: Float?,
    val avgReleaseAngle: Float?
)

@Entity(
    tableName = "outing_samples",
    foreignKeys = [
        ForeignKey(
            entity = OutingEntity::class,
            parentColumns = ["id"],
            childColumns = ["outingId"],
            onDelete = ForeignKey.CASCADE
        )
    ],
    indices = [Index("outingId")]
)
data class OutingSampleEntity(
    @PrimaryKey(autoGenerate = true) val sampleId: Long = 0,
    val outingId: Long,
    val timestampMillis: Long,
    val force: Float,
    val angle: Float,
    val speedMps: Float,
    val distanceMeters: Float,
    val lat: Double? = null,
    val lon: Double? = null
)