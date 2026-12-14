/* (c) Magnus Auvinen. See license.txt in the root of the distribution for more information. */
/* (c) Teeworlds Archive Project Contributors.                                               */
/* This is a modified version of Teeworlds - see license.txt for details.                    */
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
