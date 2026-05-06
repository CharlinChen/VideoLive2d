#include <gtest/gtest.h>
#include <fstream>
#include <cstdio>
#include "chroma_player/config_manager.h"

class ConfigTestFixture : public ::testing::Test {
protected:
    std::string tempPath_ = "test_config_temp.json";

    void writeConfig(const std::string& content) {
        std::ofstream f(tempPath_);
        f << content;
        f.close();
    }

    void TearDown() override {
        std::remove(tempPath_.c_str());
    }
};

TEST_F(ConfigTestFixture, DefaultValuesWhenFileMissing) {
    chroma_player::ConfigManager manager;
    bool result = manager.load("nonexistent_file_xyz.json");
    EXPECT_FALSE(result);
    const auto& config = manager.getConfig();
    EXPECT_EQ(config.defaultVideoPath, "");
    EXPECT_EQ(config.chromaKey.keyR, 0);
    EXPECT_EQ(config.chromaKey.keyG, 0);
    EXPECT_EQ(config.chromaKey.keyB, 255);
    EXPECT_EQ(config.chromaKey.tolerance, 30);
    EXPECT_EQ(config.transitionMode, chroma_player::TransitionMode::Immediate);
    EXPECT_EQ(config.windowWidth, 640);
    EXPECT_EQ(config.windowHeight, 480);
}

TEST_F(ConfigTestFixture, DefaultValuesWhenMalformedJSON) {
    writeConfig("{ this is not valid json !!!");
    chroma_player::ConfigManager manager;
    bool result = manager.load(tempPath_);
    EXPECT_FALSE(result);
    const auto& config = manager.getConfig();
    EXPECT_EQ(config.windowWidth, 640);
    EXPECT_EQ(config.chromaKey.keyB, 255);
}

TEST_F(ConfigTestFixture, ParsesFullConfig) {
    writeConfig("{\"default_video\":\"my_video.mp4\",\"chroma_key\":{\"color\":\"#00FF00\",\"tolerance\":50},\"transition_mode\":\"wait\",\"window\":{\"width\":1280,\"height\":720,\"x\":200,\"y\":300}}");
    chroma_player::ConfigManager manager;
    bool result = manager.load(tempPath_);
    EXPECT_TRUE(result);
    const auto& config = manager.getConfig();
    EXPECT_EQ(config.defaultVideoPath, "my_video.mp4");
    EXPECT_EQ(config.chromaKey.keyR, 0);
    EXPECT_EQ(config.chromaKey.keyG, 255);
    EXPECT_EQ(config.chromaKey.keyB, 0);
    EXPECT_EQ(config.chromaKey.tolerance, 50);
    EXPECT_EQ(config.transitionMode, chroma_player::TransitionMode::WaitForEnd);
    EXPECT_EQ(config.windowWidth, 1280);
    EXPECT_EQ(config.windowHeight, 720);
    EXPECT_EQ(config.windowX, 200);
    EXPECT_EQ(config.windowY, 300);
}

TEST_F(ConfigTestFixture, PartialConfigUsesDefaults) {
    writeConfig("{\"default_video\":\"partial.mp4\"}");
    chroma_player::ConfigManager manager;
    bool result = manager.load(tempPath_);
    EXPECT_TRUE(result);
    const auto& config = manager.getConfig();
    EXPECT_EQ(config.defaultVideoPath, "partial.mp4");
    EXPECT_EQ(config.chromaKey.keyB, 255);
    EXPECT_EQ(config.windowWidth, 640);
}

TEST_F(ConfigTestFixture, InvalidColorUsesDefault) {
    writeConfig("{\"chroma_key\":{\"color\":\"not-a-color\"}}");
    chroma_player::ConfigManager manager;
    manager.load(tempPath_);
    const auto& config = manager.getConfig();
    EXPECT_EQ(config.chromaKey.keyR, 0);
    EXPECT_EQ(config.chromaKey.keyG, 0);
    EXPECT_EQ(config.chromaKey.keyB, 255);
}

TEST_F(ConfigTestFixture, TransitionModeImmediate) {
    writeConfig("{\"transition_mode\":\"immediate\"}");
    chroma_player::ConfigManager manager;
    manager.load(tempPath_);
    EXPECT_EQ(manager.getConfig().transitionMode, chroma_player::TransitionMode::Immediate);
}
