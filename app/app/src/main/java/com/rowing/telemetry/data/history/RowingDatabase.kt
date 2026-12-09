package com.rowing.telemetry.data.history

import android.content.Context
import androidx.room.Database
import androidx.room.Room
import androidx.room.RoomDatabase

@Database(
    entities = [OutingEntity::class, OutingSampleEntity::class],
    version = 2,
    exportSchema = false
)
abstract class RowingDatabase : RoomDatabase() {

    abstract fun outingDao(): OutingDAO

    companion object {
        @Volatile
        private var INSTANCE: RowingDatabase? = null

        fun getInstance(context: Context): RowingDatabase {
            return INSTANCE ?: synchronized(this) {
                INSTANCE ?: Room.databaseBuilder(
                    context.applicationContext,
                    RowingDatabase::class.java,
                    "rowing_telemetry.db"
                )
                    .fallbackToDestructiveMigration(dropAllTables = true)
                    .build()
                    .also { INSTANCE = it }
            }
        }
    }
}