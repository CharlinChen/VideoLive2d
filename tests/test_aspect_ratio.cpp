#include <gtest/gtest.h>
#include "chroma_player/layered_window.h"

// Tests will be implemented in task 7
TEST(AspectRatio, BasicCalculation) {
    // 1920x1080 video, resize to width 960 -> height should be 540
    int h = chroma_player::LayeredWindow::calculateHeight(960, 1920, 1080);
    EXPECT_EQ(h, 540);
}

TEST(AspectRatio, ZeroWidth) {
    int h = chroma_player::LayeredWindow::calculateHeight(960, 0, 1080);
    EXPECT_EQ(h, 0);
}
