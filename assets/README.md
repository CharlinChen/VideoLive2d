# Test Assets

## Generating a Test Video with Blue Background

Use FFmpeg to create a test video with a solid blue (#0000FF) background and a moving white circle overlay. This is useful for verifying chroma key transparency.

### Basic blue background video (10 seconds, 30fps, 640x480):

```bash
ffmpeg -f lavfi -i "color=c=blue:s=640x480:d=10:r=30" -c:v libx264 -pix_fmt yuv420p default.mp4
```

### Blue background with animated content (white circle moving across):

```bash
ffmpeg -f lavfi -i "color=c=0x0000FF:s=640x480:d=10:r=30,drawbox=x='mod(n*4,640)':y=200:w=80:h=80:color=white:t=fill" -c:v libx264 -pix_fmt yuv420p default.mp4
```

### Generate a short test audio file (5 seconds, 440Hz sine wave):

```bash
ffmpeg -f lavfi -i "sine=frequency=440:duration=5" -c:a aac test_audio.aac
```

### Custom video for triggered playback (green background, 3 seconds):

```bash
ffmpeg -f lavfi -i "color=c=0x00FF00:s=640x480:d=3:r=30" -c:v libx264 -pix_fmt yuv420p custom_video.mp4
```

## Configuration Reference

The `config.json` file supports the following fields:

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `default_video` | string | `""` | Path to the default looping video file |
| `chroma_key.color` | string | `"#0000FF"` | Hex color code for the chroma key (background to make transparent) |
| `chroma_key.tolerance` | integer | `30` | Color distance threshold for matching (0-255 range, Euclidean RGB distance) |
| `transition_mode` | string | `"immediate"` | How to handle new play requests: `"immediate"` or `"wait"` |
| `window.width` | integer | `640` | Initial window width in pixels |
| `window.height` | integer | `480` | Initial window height in pixels |
| `window.x` | integer | `100` | Initial window X position |
| `window.y` | integer | `100` | Initial window Y position |

## Notes

- The chroma key color should match the solid background color in your video
- Tolerance of 30 works well for most compressed videos (handles compression artifacts)
- Higher tolerance values will make more colors transparent (useful for noisy backgrounds)
- The `"wait"` transition mode queues new videos until the current loop finishes
- If `default_video` is empty or the file is missing, the player shows a transparent window
