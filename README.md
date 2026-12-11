<div align="center">
  <img src="assets/drawmee_logo.png" alt="Drawmee Logo" width="128" height="128" />
  <h1>Drawmee</h1>
  <p>A native Windows 11 drawing and painting application featuring refractive Liquid Glass chrome, animated menu workflows, and 1:1 Precision Touchpad Paint Pad input.</p>
</div>

<p align="center">
  <img src="docs/images/hero-brushes.png" alt="Drawmee Brushes and Refractive Liquid Glass Dock" width="100%" />
</p>

## Overview

Drawmee is built in pure C++20 on Win32, Direct3D 11, Direct2D 1.1, DirectWrite, Windows Imaging Component (WIC), and Windows Raw Input HID. It pairs an uncluttered full-bleed canvas workspace with floating frosted and refractive glass controls, GPU-rendered strokes, non-destructive multi-layer compositing, and hardware-calibrated Precision Touchpad drawing.

## Key Features

### Precision Touchpad 1:1 Paint Pad Mode
Turn a Windows Precision Touchpad into a physical 1:1 miniature drawing tablet while keeping an external mouse dedicated to cursor positioning and canvas navigation:
- **True Physical Mapping:** Reads HID physical dimensions (`x_mm` x `y_mm`) and logical touch ranges so the projected canvas boundary matches your touchpad proportions at 1:1 scale.
- **Two-Finger Gestures:** Two-finger parallel scrolling erases strokes temporarily while held; two-finger pinching adjusts stroke thickness smoothly.
- **Three- and Four-Finger Switching:** Three-finger horizontal swipes cycle tools inside the active dock group; four-finger horizontal swipes switch tool groups without triggering system OS gestures inside the app window.

<p align="center">
  <img src="docs/images/paint-pad-mode.png" alt="Paint Pad 1:1 Overlay" width="100%" />
</p>

### Canvas Objects, Selection, and Smart Image Separation
- **Ctrl + Click Object Lifting:** Hold `Ctrl` and left-click any stroke, shape, text item, or inserted image to lift it cleanly for repositioning without leaving cutouts in underlying content.
- **Image-with-Lines Prompt:** When `Ctrl + Clicking` an inserted image that has strokes drawn over it, Drawmee asks whether to move the lines together with the image or separate them—sliding the lines smoothly back to their original canvas position when choosing **Image Only**.

<p align="center">
  <img src="docs/images/image-lines-separation.png" alt="Image with Lines Separation Prompt" width="49%" />
  <img src="docs/images/shape-handles.png" alt="Interactive Shape Resize and Rotate Handles" width="49%" />
</p>

### Interactive Vector-Backed Shapes and Full Editing Suite
- **MS Paint-Style Shape Handles:** Placed shapes remain live with 8 corner/edge resize handles, a top rotation handle, horizontal/vertical flip, color inversion (`I`), and `Enter`/`Esc` commit.
- **Brush Engine:** Acrylic Brush, Calligraphy Pen, Oil Brush, Airbrush Spray, Natural Pencil, and Watercolor Wash with configurable size, opacity, and hardware/trackpad shortcuts.
- **Right-Click Context Menu & Image Placement:** Right-click anywhere on the canvas for quick actions including **Insert Image Here**, which projects an aspect-locked Liquid Glass preview frame anchored at the click point before spawning onto the canvas.
- **Curved Oil-Pastel Menu, Dark Mode, & Background Presets:** Clicking **Menu** sweeps an animated oil-pastel studio panel across the workspace with a built-in **Dark Mode** theme toggle; hovering **New Canvas** reveals **White Canvas**, **Dark Canvas**, and **Selected Color** presets.
- **Safe Save-on-Exit Confirmation:** Closing with unsaved edits prompts to **Save**, **Don't Save**, or **Cancel**.

<p align="center">
  <img src="docs/images/menu-pastel.png" alt="Animated Red Oil-Pastel Studio Menu" width="49%" />
  <img src="docs/images/save-exit-dialog.png" alt="Save Changes Exit Confirmation Dialog" width="49%" />
</p>

## Installation

### Prebuilt Windows Package
Download either package from the **Releases** page:
- `Drawmee-v1.0.0-Setup.exe`: Self-extracting Windows installer that installs to `%LOCALAPPDATA%\Programs\Drawmee` and creates Start Menu and Desktop shortcuts.
- `Drawmee-v1.0.0-win64.zip`: Standalone portable archive—extract and run `Drawmee.exe`.

### System Requirements
- Windows 10 (build 1903+) or Windows 11 (x64)
- Direct3D 11 / Direct2D 1.1 compatible GPU
- Optional: Windows Precision Touchpad + external mouse for 1:1 Paint Pad mode

## Building from Source

Prerequisites: Visual Studio 2022/2026 C++ Desktop toolchain (MSVC), CMake 3.24+, and Ninja.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The compiled executable and copied `assets/` directory will be in `build/`.

To run the headless offscreen verification suite:

```powershell
.\build\Drawmee.exe --verify-capture="path\to\output"
```

## Shortcuts

| Shortcut | Action |
| :--- | :--- |
| `Ctrl + Click` | Select individual stroke, shape, text, or image |
| `Ctrl + Z` / `Ctrl + Y` | Undo / Redo |
| `Ctrl + N` / `Ctrl + O` / `Ctrl + S` | New canvas / Open / Save |
| `Ctrl + 1` .. `Ctrl + 6` | Switch brush preset |
| `[` / `]` | Decrease / Increase brush thickness |
| `I` (with placed shape) | Invert placed shape colors |
| `Enter` / `Esc` | Commit active shape or text / Dismiss overlay |
| `R` (Paint Pad active) | Reposition Paint Pad boundary |
| `Ctrl + Wheel` / `Shift + Wheel` | Smooth zoom / Horizontal pan |

## License

Licensed under the [MIT License](LICENSE).
