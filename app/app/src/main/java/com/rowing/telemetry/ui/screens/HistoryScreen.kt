package com.rowing.telemetry.ui.screens

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Card
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.rowing.telemetry.data.history.OutingEntity
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import androidx.compose.ui.unit.sp


@Composable
fun HistoryScreen(
    outings: List<OutingEntity>,
    onDeleteOuting: (Long) -> Unit,
    onBackToHome: () -> Unit,
    modifier: Modifier = Modifier
) {
    var selectedOutingId by remember { mutableStateOf<Long?>(null) }
    var outingPendingDelete by remember { mutableStateOf<OutingEntity?>(null) }

    val selectedOuting = outings.firstOrNull { it.id == selectedOutingId }

    BackHandler(enabled = selectedOuting != null) {
        selectedOutingId = null
    }

    outingPendingDelete?.let { target ->
        AlertDialog(
            onDismissRequest = { outingPendingDelete = null },
            title = { Text("Delete Outing?") },
            text = {
                Text("This permanently deletes ${formatOutingDateTime(target.startTimeMillis)} and all recorded samples for this outing.")
            },
            confirmButton = {
                TextButton(
                    onClick = {
                        onDeleteOuting(target.id)
                        if (selectedOutingId == target.id) {
                            selectedOutingId = null
                        }
                        outingPendingDelete = null
                    }
                ) {
                    Text("Delete", color = MaterialTheme.colorScheme.error)
                }
            },
            dismissButton = {
                TextButton(onClick = { outingPendingDelete = null }) {
                    Text("Cancel")
                }
            }
        )
    }

    if (selectedOuting != null) {
        OutingStatsDetailView(
            outing = selectedOuting,
            onBack = { selectedOutingId = null },
            onRequestDelete = { outingPendingDelete = selectedOuting },
            modifier = modifier
        )
    } else {
        Column(
            modifier = modifier
                .fillMaxSize()
                .padding(16.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically
            ) {
                IconButton(onClick = onBackToHome) {
                    Icon(
                        imageVector = Icons.AutoMirrored.Filled.ArrowBack,
                        contentDescription = "Back to Home"
                    )
                }
                Text(
                    text = "Outing History",
                    fontSize = 28.sp,
                    fontWeight = FontWeight.Bold,
                    modifier = Modifier.padding(start = 8.dp)
                )
            }

            Spacer(modifier = Modifier.height(12.dp))

            if (outings.isEmpty()) {
                Text(
                    text = "No saved outings yet.",
                    style = MaterialTheme.typography.bodyLarge,
                    modifier = Modifier.padding(top = 24.dp)
                )
            } else {
                LazyColumn(
                    modifier = Modifier.fillMaxSize(),
                    contentPadding = PaddingValues(bottom = 16.dp),
                    verticalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    items(outings, key = { it.id }) { outing ->
                        Card(
                            modifier = Modifier
                                .fillMaxWidth()
                                .clickable { selectedOutingId = outing.id }
                        ) {
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .padding(16.dp),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.SpaceBetween
                            ) {
                                Column(modifier = Modifier.weight(1f)) {
                                    Text(
                                        text = formatOutingDateTime(outing.startTimeMillis),
                                        style = MaterialTheme.typography.titleMedium,
                                        fontWeight = FontWeight.SemiBold
                                    )
                                    Spacer(modifier = Modifier.height(4.dp))
                                    Text(
                                        text = "${formatDuration(outing.durationMillis)} · ${"%.1f".format(outing.distanceMeters)} m",
                                        style = MaterialTheme.typography.bodyMedium
                                    )
                                }
                                IconButton(onClick = { outingPendingDelete = outing }) {
                                    Icon(
                                        imageVector = Icons.Default.Delete,
                                        contentDescription = "Delete Outing"
                                    )
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun OutingStatsDetailView(
    outing: OutingEntity,
    onBack: () -> Unit,
    onRequestDelete: () -> Unit,
    modifier: Modifier = Modifier
) {
    Column(
        modifier = modifier
            .fillMaxSize()
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                IconButton(onClick = onBack) {
                    Icon(
                        imageVector = Icons.AutoMirrored.Filled.ArrowBack,
                        contentDescription = "Back to History"
                    )
                }
                Text(
                    text = formatOutingDateTime(outing.startTimeMillis),
                    fontSize = 20.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.padding(start = 8.dp)
                )
            }
            IconButton(onClick = onRequestDelete) {
                Icon(
                    imageVector = Icons.Default.Delete,
                    contentDescription = "Delete Outing"
                )
            }
        }

        StatRow("Split (per 500m)", outing.avgSplitSecPer500m?.let { "${formatDuration((it * 1000f).toLong())} /500m" } ?: "—")
        StatRow("Peak Force", "${"%.1f".format(outing.peakForce)}")
        StatRow("Total Time", formatDuration(outing.durationMillis))
        StatRow("Average SPM", outing.avgSPM?.let { "${"%.1f".format(it)} spm" } ?: "—")
        StatRow("Average Catch Angle", outing.avgCatchAngle?.let { "${"%.1f".format(it)}°" } ?: "—")
        StatRow("Average Release Angle", outing.avgReleaseAngle?.let { "${"%.1f".format(it)}°" } ?: "—")
    }
}

@Composable
private fun StatRow(label: String, value: String) {
    Card(modifier = Modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 14.dp),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(text = label, style = MaterialTheme.typography.bodyLarge)
            Text(
                text = value,
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold
            )
        }
    }
}

private fun formatOutingDateTime(millis: Long): String {
    val formatter = SimpleDateFormat("MMM d, yyyy · h:mm a", Locale.getDefault())
    return formatter.format(Date(millis))
}

private fun formatDuration(durationMillis: Long): String {
    val totalSeconds = (durationMillis / 1000L).coerceAtLeast(0L)
    val hours = totalSeconds / 3600L
    val minutes = (totalSeconds % 3600L) / 60L
    val seconds = totalSeconds % 60L
    return if (hours > 0L) {
        "%d:%02d:%02d".format(hours, minutes, seconds)
    } else {
        "%02d:%02d".format(minutes, seconds)
    }
}