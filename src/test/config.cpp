/* (c) Teeworlds Archive Project Contributors. See license.txt. */
#include <gtest/gtest.h>

#include <engine/config.h>

// Quotes and backslashes must survive being written to a config file.
TEST(Config, EscapeParam)
{
	char aBuf[64];
	EscapeParam(aBuf, "ctf1", sizeof(aBuf));
	EXPECT_STREQ(aBuf, "ctf1");
	EscapeParam(aBuf, "say \"hi\" \\ bye", sizeof(aBuf));
	EXPECT_STREQ(aBuf, "say \\\"hi\\\" \\\\ bye");
	EscapeParam(aBuf, "", sizeof(aBuf));
	EXPECT_STREQ(aBuf, "");
}
