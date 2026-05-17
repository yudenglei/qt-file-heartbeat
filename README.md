# Qt File Heartbeat

C++ Qt header-only file-based heartbeat detection for inter-process liveness monitoring.

## How It Works

Each process periodically `touch`es its own heartbeat file (updating only the modification time),
and monitors the peer's heartbeat file. If the peer's file modification time exceeds the timeout threshold,
the peer is considered dead.

```
Process A                    Process B
┌──────────┐                ┌──────────┐
│ Every 5s  │                │ Every 5s  │
│ touch     │                │ touch     │
│ hb_A.lock │                │ hb_B.lock │
└────┬──────┘                └────┬──────┘
     │                            │
     ▼                            ▼
hb_A.lock ◄── monitor ──── Process B
Process A ──── monitor ───► hb_B.lock
```

## Features

- **Dual detection**: `QFileSystemWatcher` for fast notification + `QTimer` polling as fallback
- **Three-state model**: `Unknown` (never started) / `Alive` / `Dead` (timed out)
- **Qt 6.5+ native API**: Uses `QFile::setFileTime()` for mtime-only updates
- **Header-only**: Drop `FileHeartbeat.h` into any Qt project
- **Cross-platform**: Works on Windows, Linux, macOS

## Build

```bash
mkdir build && cd build
cmake -DCMAKE_PREFIX_PATH=<Qt6_path> ..
cmake --build . --config Release
```

## Run Demo

```bash
# Terminal 1
./file_heartbeat A

# Terminal 2
./file_heartbeat B
# Ctrl+C either one -> the other detects peer dead
```

## Run Tests

```bash
ctest -C Release --output-on-failure
```

## Usage

```cpp
#include "FileHeartbeat.h"

// Process A
FileHeartbeat hb("A", "/tmp/heartbeat_A", "/tmp/heartbeat_B", 5000, 15000);
connect(&hb, &FileHeartbeat::peerAlive, []() { qDebug() << "Peer is alive!"; });
connect(&hb, &FileHeartbeat::peerDead, []() { qDebug() << "Peer is dead!"; });
hb.start();
```

## Parameters

| Parameter     | Default | Description                          |
|---------------|---------|--------------------------------------|
| heartbeatMs   | 5000    | How often to touch the heartbeat file|
| timeoutMs     | 15000   | How long before declaring peer dead  |

**Rule**: `timeoutMs >= heartbeatMs * 2` (enforced by Q_ASSERT)

## Why Not Socket?

- No port conflicts
- No firewall issues
- Simple and debuggable (just `ls -la` the heartbeat files)
- Works even when processes start at different times

## License

MIT
