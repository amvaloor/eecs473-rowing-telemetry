package com.rowing.telemetry.ui.screens

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.History
import androidx.compose.material.icons.filled.Map
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.rowing.telemetry.ui.components.RowingVerticalDivider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue

@Composable
fun HomeScreen(
    modifier: Modifier = Modifier.Companion,
    navigator: (NavScreen) -> Unit,
    toggleMap: () -> Unit = {},
    toggleHistory: () -> Unit = {},
    setUser: (Int) -> Unit = {}
) {
    var showRowerDialog by rememberSaveable { mutableStateOf(false) }

    if (showRowerDialog) {
        AlertDialog(
            onDismissRequest = { showRowerDialog = false },
            title = { Text("Select Rower Number") },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    for (row in 0..1) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.spacedBy(8.dp)
                        ) {
                            for (col in 1..4) {
                                val seat = row * 4 + col
                                Button(
                                    onClick = {
                                        setUser(seat)
                                        showRowerDialog = false
                                        navigator(NavScreen.ROWER)
                                    },
                                    modifier = Modifier.weight(1f)
                                ) {
                                    Text(text = "$seat", fontSize = 20.sp)
                                }
                            }
                        }
                    }
                }
            },
            confirmButton = {},
            dismissButton = {
                TextButton(onClick = { showRowerDialog = false }) {
                    Text("Cancel")
                }
            }
        )
    }

    Column(
        modifier = modifier.fillMaxSize()
    ) {
        Box(
            modifier = Modifier.fillMaxWidth(),
            contentAlignment = Alignment.TopCenter
        ) {
            Text(
                text = "Choose Option",
                fontSize = 48.sp
            )
        }
        Row(
            modifier = Modifier
                .padding(horizontal = 24.dp, vertical = 20.dp)
                .fillMaxWidth()
                .weight(1f),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(16.dp)
        ) {
            Column(
                modifier = Modifier
                    .weight(1f)
                    .fillMaxHeight(),
                verticalArrangement = Arrangement.spacedBy(16.dp)
            ) {
                Button(
                    modifier = Modifier
                        .weight(1f)
                        .fillMaxHeight()
                        .fillMaxWidth(),
                    onClick = {
                        showRowerDialog = true
                    },
                    shape = RoundedCornerShape(48.dp),
                    contentPadding = PaddingValues(16.dp)
                ) {
                    Text(
                        text = "I am a rower",
                        fontSize = 48.sp,
                        lineHeight = 50.sp,
                        textAlign = TextAlign.Center
                    )
                }
                Button(
                    modifier = Modifier
                        .weight(1f)
                        .fillMaxHeight()
                        .fillMaxWidth(),
                    onClick = {
                        setUser(0)
                        navigator(NavScreen.COACH)
                    },
                    shape = androidx.compose.foundation.shape.RoundedCornerShape(48.dp),
                    contentPadding = PaddingValues(16.dp)
                ) {
                    Text(
                        text = "I am a coach",
                        fontSize = 48.sp,
                        lineHeight = 50.sp,
                        textAlign = TextAlign.Center
                    )
                }
            }
            RowingVerticalDivider()
            IconButton(
                onClick = toggleMap,
                modifier = Modifier
                    .weight(0.5f)
                    .fillMaxHeight(),
                shape = androidx.compose.foundation.shape.RoundedCornerShape(48.dp)
            ) {
                Icon(
                    imageVector = Icons.Default.Map,
                    contentDescription = "Open Map",
                    modifier = Modifier
                        .fillMaxSize()
                        .padding(12.dp)
                )
            }
            RowingVerticalDivider()
            IconButton(
                onClick = toggleHistory,
                modifier = Modifier
                    .weight(0.5f)
                    .fillMaxHeight(),
                shape = androidx.compose.foundation.shape.RoundedCornerShape(48.dp)
            ) {
                Icon(
                    imageVector = Icons.Default.History,
                    contentDescription = "Open History",
                    modifier = Modifier
                        .fillMaxSize()
                        .padding(12.dp)
                )
            }
        }
    }
}