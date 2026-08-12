# Windows Photo Viewer GIF Support 🖼️✨

Add animated GIF playback to the classic **Windows Photo Viewer** on **Windows 7, Windows 10, and Windows 11**.

The classic Windows Photo Viewer can open GIF files, but it only displays the first frame. This project adds smooth animated GIF playback by seamlessly integrating a lightweight overlay into the native viewer process—without modifying or replacing any Windows system files.

---

## Why?

If you prefer the lightweight, familiar Windows Photo Viewer over the modern Photos app, this project lets you continue using it while adding full animated GIF playback that behaves like a native feature.

---

## Features

* **Native Experience:** Launches the classic Windows Photo Viewer (`PhotoViewer.dll`) while transparently adding animated GIF playback.
* **Runtime API Hooking:** Uses [MinHook](https://github.com/TsudaKageyu/minhook) to detect when Windows Photo Viewer opens GIF files.
* **Smooth GDI+ Playback:** Renders animated GIF frames with proper timing, scaling, and looping.
* **Automatic Window Synchronization:** Keeps the animation perfectly aligned with the native viewer during resizing and movement.
* **No System Modifications:** Does not patch, replace, or modify any Windows system files.
* **Lightweight:** Small native C++20 application with minimal runtime overhead.

---

## How It Works

1. **GIF Detection:** Intercepts `CreateFileW` to detect when Windows Photo Viewer opens a `.gif` file.
2. **Viewer Hosting:** Dynamically loads `PhotoViewer.dll` and invokes `ImageView_FullscreenW` to launch the native Windows Photo Viewer.
3. **Window Synchronization:** Detects creation of the `Photo_Lightweight_Viewer` window using `SetWindowsHookExW`, subclasses it, and keeps the overlay synchronized with resizing and movement.
4. **Animated Overlay:** Creates a synchronized child window that renders animated GIF frames using GDI+ while preserving the original viewing experience.

---

## Prerequisites

To build this project from source, you will need:

- A compiler supporting **C++20** (Microsoft Visual Studio 2022 or newer recommended)
- **CMake 3.15** or later

---

## Building

Clone the repository:

```bash
git clone https://github.com/GujaStudios/Windows-Photo-Viewer-GIF-Support.git
cd Windows-Photo-Viewer-GIF-Support
```

Create a build directory and compile the project:

```bash
mkdir build
cd build

cmake -DCMAKE_BUILD_TYPE=Release ..
cmake --build . --config Release
```

> **Note:** MinHook is automatically downloaded during CMake configuration using `FetchContent`.

---

## Usage

Build the project or download the compiled executable (`WpvGif.exe`).

Open an animated GIF using:

```bash
WpvGif.exe "C:\path\to\animation.gif"
```

Alternatively, set **WpvGif.exe** as the default application for `.gif` files.

The application launches the classic Windows Photo Viewer while transparently adding smooth animated GIF playback.

---

## Compatibility

| Windows Version | Supported |
|-----------------|-----------|
| Windows 7 | ✅ |
| Windows 10 | ✅ |
| Windows 11 | ✅ |

---

## Technologies Used

- C++20
- Win32 API
- GDI+
- MinHook
- CMake


---
# WpvGif v1.1 (x64)

## 🆕 What's New in v1.1
* Fixed a bug where navigating to a GIF from a static image (JPG/PNG) would cause the GIF not to animate. Gifs now animate seamlessly regardless of what image type is opened first.

---


## License

This project is open source and released under the **Unlicense**.

See the [LICENSE](LICENSE) file for details.
