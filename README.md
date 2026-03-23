# ClipMaker

A native C++ video clip extraction tool built with SDL2 and FFmpeg.

## Features

- Hardware-accelerated video playback via SDL2 + FFmpeg decode pipeline
- Visual timeline scrubber with In/Out point markers
- Stream-copy extraction (fast, keyframe-aligned) or re-encode (H.264+AAC, frame-accurate)
- Keyboard shortcuts for efficient clip marking
- Supports MP4, MOV, MKV, AVI, WebM, FLV, and more

## Dependencies

- SDL2, SDL2_ttf, SDL2_gfx
- FFmpeg libraries: libavcodec, libavformat, libavutil, libswscale, libswresample
- CMake 3.16+, C++17 compiler
- `zenity` or `kdialog` for file dialogs

```bash
sudo apt-get install -y \
  libsdl2-dev libsdl2-ttf-dev libsdl2-gfx-dev \
  libavcodec-dev libavformat-dev libavutil-dev \
  libswscale-dev libswresample-dev \
  cmake build-essential zenity
```

## Build

```bash
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j$(nproc)
```

## Run

```bash
./build/clipmaker [optional_video_file]
```

## Keyboard Shortcuts

| Key            | Action                        |
|----------------|-------------------------------|
| Space          | Play / Pause                  |
| I              | Set In point                  |
| O              | Set Out point                 |
| Left / Right   | Skip ±5 seconds               |
| Shift+Left/Right | Skip ±1 second              |
| Home / End     | Jump to start / end           |
| Ctrl+E         | Extract clip                  |
| Ctrl+O         | Open file                     |
