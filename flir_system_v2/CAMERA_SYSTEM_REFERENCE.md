# FLIR M364C LR Technical Reference Manual

## 1. System Overview

**Device:** FLIR M364C LR (Long Range)  
**Type:** Dual-Sensor Marine Thermal Camera System  
**Sensors:** 
*   **Thermal:** 640 x 512 VOx Microbolometer (30 Hz)
*   **Visible:** High Definition Color Low Light Camera (30x Optical Zoom)
**Control Interface:** FLIR Nexus API (HTTP/JSON)  
**Streaming Interface:** RTSP (H.264)

## 2. Network Configuration

| Parameter | Value | Notes |
|---|---|---|
| **Camera IP** | `169.254.52.101` | Static Link-Local |
| **Host IP** | `169.254.52.1` | Recommended Host Configuration |
| **Subnet Mask** | `255.255.0.0` | /16 Prefix |
| **HTTP Port** | `80` | Nexus API Control |
| **RTSP Port** | `8554` | Video Streaming |
| **Credentials** | `admin` / `Asdfgh918273` | Default Factory Login |

## 3. Video Streams

The camera provides two simultaneous H.264 encoded streams via RTSP.

| Stream Type | RTSP URL | Resolution | Codec | Description |
|---|---|---|---|---|
| **Visible (RGB)** | `rtsp://169.254.52.101:8554/vis.0` | 1920x1080 (Typical) | H.264 | Low-light color camera with 30x optical zoom. |
| **Thermal (IR)** | `rtsp://169.254.52.101:8554/ir.0` | 640x512 | H.264 | Thermal imagery with digital zoom support. |

### Timestamping
The streams contain **Hardware Timestamps** embedded in the H.264 SEI (Supplemental Enhancement Information) NAL units. The custom driver in this project extracts these nanosecond-precision timestamps to synchronize frames accurately, bypassing network latency jitter.

## 4. FLIR Nexus API Reference

**Base URL:** `http://169.254.52.101/Nexus.cgi`

All API calls require a valid Session ID or the `tokenoverride=1` parameter (for internal networks).

### 4.1 Authentication

**Get Session ID:**
```bash
# Returns a 32-char hex session ID
curl --silent "http://169.254.52.101/Nexus.cgi?action=SERVERWhoAmI" | jq -r '.SERVERWhoAmI.Id'
```

**Request Control:**
*Required before sending movement commands.*
```bash
curl "http://169.254.52.101/Nexus.cgi?session=$ID&action=SERVERRemoteControlRequest&Forced=1"
```

### 4.2 PTZ Controls (Pan-Tilt-Zoom)

| Action | Parameter | Range | Example |
|---|---|---|---|
| `PTAzimuthElevationSet` | `Azimuth` | 0.0 - 360.0 | `Azimuth=180.5` |
| | `Elevation` | -90.0 - 109.0 | `Elevation=45.0` |
| `PTAzimuthElevationGet` | - | - | - |

**Example:**
```bash
curl "http://169.254.52.101/Nexus.cgi?action=PTAzimuthElevationSet&Azimuth=90&Elevation=0&tokenoverride=1"
```

### 4.3 Zoom Controls

| Action | Parameter | Range | Description |
|---|---|---|---|
| `DLTVFOVMagnificationSet` | `Magnification` | 1.0 - 32.0 | Sets the currently used visible-camera zoom path |
| `VisZoomSet`* | `Position` | 0 - 100 | Sets Optical Zoom (if supported by FW) |

*Note: In this codebase, `DLTVFOVMagnificationSet/Get` is the active zoom path used for saved frame metadata and UI zoom readback. Optical zoom commands may still vary by firmware version.*

### 4.4 Stabilization

Gyroscopic stabilization can be toggled independently for elevation (vertical) and azimuth (horizontal).

| Function | Action | Parameter |
|---|---|---|
| **Vertical Gyro** | `PTGyroStabilizationSet` | `Status=1` (On), `Status=0` (Off) |
| **Horizontal Gyro** | `PTAzimuthGyroStabilizationSet` | `Status=1` (On), `Status=0` (Off) |

## 5. Storage Configuration

The system is configured to record high-bandwidth data to an external SSD to prevent frame drops.

*   **Mount Point:** `/media/imsel/4TBSSD/`
*   **Data Directory:** `/media/imsel/4TBSSD/Data/`
*   **Recording Formats:**
    *   **HDF5:** Scientific Data (Raw Frames + Metadata)
    *   **MP4:** H.264 Video (Visual + Thermal)
    *   **PNG:** Lossless Snapshots (Sampled)

## 6. Troubleshooting

*   **No Stream:** Check if `rtsp://169.254.52.101:8554` is reachable via VLC (`cvlc rtsp://...`).
*   **Control Latency:** Ensure `SERVERRemoteControlRequest` was sent.
*   **Sync Issues:** Check `flir_system.log` for "SEI NAL unit" warnings. If hardware timestamps are missing, the driver falls back to system arrival time.
