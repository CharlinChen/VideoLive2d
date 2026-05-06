"""
Chroma Key Desktop Video Player - Python Interface

Usage:
    import chroma_player

    # Start the player with default config
    chroma_player.start("config.json")

    # Play a custom video with audio for 10 seconds
    chroma_player.play("video.mp4", "audio.mp3", 10.0)

    # Stop the player
    chroma_player.stop()
"""

import subprocess
import os
import json
import time
import threading
import socket

# Error codes
ERR_ALREADY_RUNNING = -1
ERR_INIT_FAILED = -2
ERR_NOT_RUNNING = -3
ERR_INVALID_VIDEO_PATH = -4
ERR_INVALID_DURATION = -5

_process = None
_sock = None
_lock = threading.Lock()

# Default path to the executable
_exe_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "chroma_player.exe")


def set_exe_path(path):
    """Set the path to the chroma_player executable."""
    global _exe_path
    _exe_path = path


def start(config_path="config.json"):
    """
    Start the player in a background process.

    Args:
        config_path: Path to the JSON configuration file.

    Returns:
        0 on success, negative error code on failure.
    """
    global _process

    with _lock:
        if _process is not None and _process.poll() is None:
            return ERR_ALREADY_RUNNING

        if not os.path.exists(_exe_path):
            print(f"Error: Executable not found at {_exe_path}")
            return ERR_INIT_FAILED

        try:
            _process = subprocess.Popen(
                [_exe_path, "--config", config_path],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0
            )
            # Give it a moment to initialize
            time.sleep(0.5)

            if _process.poll() is not None:
                stderr = _process.stderr.read().decode('utf-8', errors='replace')
                print(f"Error: Player exited immediately. {stderr}")
                _process = None
                return ERR_INIT_FAILED

            return 0
        except Exception as e:
            print(f"Error starting player: {e}")
            return ERR_INIT_FAILED


def play(video_path, audio_path="", duration=10.0):
    """
    Send a play command to the running player via stdin.

    Args:
        video_path: Path to the video file.
        audio_path: Path to the audio file (empty string for no audio).
        duration: Playback duration in seconds.

    Returns:
        0 on success, negative error code on failure.
    """
    global _process

    with _lock:
        if _process is None or _process.poll() is not None:
            return ERR_NOT_RUNNING

        if not video_path:
            return ERR_INVALID_VIDEO_PATH

        if duration <= 0:
            return ERR_INVALID_DURATION

        try:
            cmd = json.dumps({
                "command": "play",
                "video_path": video_path,
                "audio_path": audio_path,
                "duration": duration
            }) + "\n"
            _process.stdin.write(cmd.encode('utf-8'))
            _process.stdin.flush()
            return 0
        except Exception as e:
            print(f"Error sending play command: {e}")
            return ERR_NOT_RUNNING


def stop():
    """
    Stop the player and release all resources.

    Returns:
        0 on success, negative error code on failure.
    """
    global _process

    with _lock:
        if _process is None:
            return ERR_NOT_RUNNING

        try:
            _process.terminate()
            _process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            _process.kill()
            _process.wait()
        except Exception:
            pass

        _process = None
        return 0


def is_running():
    """Check if the player is currently running."""
    with _lock:
        return _process is not None and _process.poll() is None
