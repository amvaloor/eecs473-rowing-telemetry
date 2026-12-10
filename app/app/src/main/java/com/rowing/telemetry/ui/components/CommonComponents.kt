package com.rowing.telemetry.ui.components

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Pause
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material3.Button
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Text
import androidx.compose.material3.VerticalDivider
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

@Composable
fun RowingHorizontalDivider(modifier: Modifier = Modifier.Companion) {
    HorizontalDivider(
        modifier = modifier
            .fillMaxWidth()
            .padding(16.dp),
        thickness = 2.dp,
        color = Color.Gray
    )
}

@Composable
fun RowingVerticalDivider(modifier: Modifier = Modifier.Companion) {
    VerticalDivider(
        modifier = modifier
            .fillMaxHeight()
            .padding(16.dp),
        thickness = 2.dp,
        color = Color.Gray
    )
}

@Composable
fun SingleValDisplay(
    name: String,
    data: String,
    modifier: Modifier = Modifier.Companion
) {
    Column(
        modifier = modifier.fillMaxWidth(),
        verticalArrangement = Arrangement.Center
    ) {
        Text(
            text = name,
            fontSize = 20.sp
        )
        Text(
            text = data,
            fontSize = 36.sp,
            modifier = Modifier.align(Alignment.CenterHorizontally)
        )
    }
}

@Composable
fun NavPanel(
    modifier: Modifier = Modifier.Companion,
    goToHome: () -> Unit,
    isPaused: Boolean = false,
    togglePause: () -> Unit = {},
    onOuting: Boolean = false,
    toggleOutingStatus: () -> Unit = {}
) {
    Row(
        modifier = modifier.padding(horizontal = 8.dp, vertical = 8.dp)
    ) {
        Button(
            onClick = toggleOutingStatus,
            modifier = Modifier
                .weight(1f)
                .fillMaxHeight(),
            shape = RoundedCornerShape(48.dp),
        ) {
            Text(
                text = if (onOuting) "End Outing" else "Start Outing",
                fontSize = 18.sp,
                lineHeight = 20.sp,
                textAlign = TextAlign.Center
            )
        }
        RowingVerticalDivider()
        IconButton(
            onClick = togglePause,
            modifier = Modifier
                .weight(1f)
                .fillMaxHeight(),
            shape = androidx.compose.foundation.shape.RoundedCornerShape(48.dp)
        ) {
            Icon(
                imageVector = if (isPaused) Icons.Default.PlayArrow else Icons.Default.Pause,
                contentDescription = if (isPaused) "Play Button" else "Pause Button",
                modifier = Modifier.fillMaxSize()
            )
        }
        RowingVerticalDivider()
        Button(
            onClick = goToHome,
            modifier = Modifier
                .weight(1f)
                .fillMaxHeight(),
            shape = androidx.compose.foundation.shape.RoundedCornerShape(48.dp)
        ) {
            Text(
                text = "Back",
                fontSize = 18.sp,
                lineHeight = 20.sp,
                textAlign = TextAlign.Center
            )
        }
    }
}