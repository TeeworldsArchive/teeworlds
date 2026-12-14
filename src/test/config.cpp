/* (c) Teeworlds Archive Project Contributors. See license.txt. */
#include <gtest/gtest.h>

#include <engine/config.h>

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
