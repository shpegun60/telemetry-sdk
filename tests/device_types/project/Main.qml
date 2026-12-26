import QtQuick
import Telemetry

Item {
    TelemetryField { id: temperature; session: Device; path: "room/Temperature" }
    TelemetryField { id: limit; session: Device; path: "room/Limit" } // changed: room/Limit
    TelemetryPlot {
        session: Device
        paths: [
            "room/Temperature",
            "room/Limits" // lacks
        ]
    }
}
