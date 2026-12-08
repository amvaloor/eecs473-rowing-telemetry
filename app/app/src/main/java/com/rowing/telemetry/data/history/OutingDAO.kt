package com.rowing.telemetry.data.history

import androidx.room.Dao
import androidx.room.Insert
import androidx.room.Query
import androidx.room.Transaction
import kotlinx.coroutines.flow.Flow

@Dao
interface OutingDAO {

    @Query("SELECT * FROM outings ORDER BY startTimeMillis DESC")
    fun observeOutings(): Flow<List<OutingEntity>>

    @Query("SELECT * FROM outings WHERE id = :outingId LIMIT 1")
    suspend fun getOutingById(outingId: Long): OutingEntity?

    @Query("SELECT * FROM outing_samples WHERE outingId = :outingId ORDER BY timestampMillis ASC")
    suspend fun getSamplesForOuting(outingId: Long): List<OutingSampleEntity>

    @Insert
    suspend fun insertOuting(outing: OutingEntity): Long

    @Insert
    suspend fun insertSamples(samples: List<OutingSampleEntity>)

    @Transaction
    suspend fun insertOutingWithSamples(
        outing: OutingEntity,
        samples: List<OutingSampleEntity>
    ): Long {
        val outingId = insertOuting(outing)
        if (samples.isNotEmpty()) {
            insertSamples(samples.map { it.copy(outingId = outingId) })
        }
        return outingId
    }

    @Query("DELETE FROM outings WHERE id = :outingId")
    suspend fun deleteOutingById(outingId: Long)
}