#include <gtest/gtest.h>
#include "chroma_player/chroma_key_renderer.h"

// Tests will be implemented in task 3
TEST(ChromaKeyRenderer, Placeholder) {
    chroma_player::ChromaKeyRenderer renderer;
    chroma_player::ChromaKeyConfig config;
    renderer.setConfig(config);
    EXPECT_EQ(renderer.getConfig().keyB, 255);
}
