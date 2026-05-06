"""
Chroma Key Desktop Player - Python 调用示例

使用前请确保已编译 build/chroma_player.exe，
并且 build/config.json 和视频文件已就位。
"""

import sys
import os
import time

# 添加 python 目录到路径
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "python"))
import chroma_player

# 设置 exe 路径
exe_path = os.path.join(os.path.dirname(__file__), "build", "chroma_player.exe")
chroma_player.set_exe_path(exe_path)

# 配置文件路径
config_path = os.path.join(os.path.dirname(__file__), "build", "config.json")

print("启动播放器...")
result = chroma_player.start(config_path)
if result != 0:
    print(f"启动失败，错误码: {result}")
    sys.exit(1)

print("播放器已启动，正在播放默认视频")
print("等待 5 秒...")
time.sleep(5)

# 播放自定义视频（使用 example_video.mp4 演示）
video_path = os.path.join(os.path.dirname(__file__), "build", "example_video.mp4")
print(f"发送播放命令: {video_path}, 时长 8 秒")
result = chroma_player.play(video_path, "", 28.0)
print(f"播放命令结果: {result}")

print("等待 30 秒...")
time.sleep(30)

chroma_player.play(video_path, "", 28.0)
time.sleep(30)

# 停止播放器
print("停止播放器...")
chroma_player.stop()
print("完成")
