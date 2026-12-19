#include <gtest/gtest.h>
#include "utils/filesystem_utils.h"

using orbfox::utils::ExternalScheme;

TEST(ExternalSchemeTest, LinksForAnotherApp) {
    EXPECT_EQ(ExternalScheme("claude://claude.ai/magic-link?client=desktop_app"), "claude");
    EXPECT_EQ(ExternalScheme("mailto:someone@example.com"), "mailto");
    EXPECT_EQ(ExternalScheme("SLACK://open"), "slack");
    EXPECT_EQ(ExternalScheme("itms-apps://x"), "itms-apps");
}

TEST(ExternalSchemeTest, WhatTheBrowserLoadsItself) {
    for (const char* url : {"https://example.com/a:b", "HTTP://example.com", "about:blank", "blob:https://x/1", "data:text/html,x",
                            "javascript:void(0)", "orbfox://settings", "devtools://devtools", "file:///etc/hosts"}) {
        EXPECT_EQ(ExternalScheme(url), "") << url;
    }
}

TEST(ExternalSchemeTest, NeverHandedToTheSystemOrNotAUrl) {
    for (const char* url : {"", ":", "://x", "afp://server", "shell:startup", "example.com", "what is claude://", "/path:1", "1a://x"}) {
        EXPECT_EQ(ExternalScheme(url), "") << url;
    }
}
