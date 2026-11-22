/* (c) Magnus Auvinen. See license.txt in the root of the distribution for more information. */
/* (c) Teeworlds Archive Project Contributors.                                               */
/* This is a modified version of Teeworlds - see license.txt for details.                    */
#include <base/system/string.h>
#include "test.h"

#include <gtest/gtest.h>

#include <engine/storage.h>
#include <engine/shared/filecollection.h>

TEST(Storage, FindFile)
{
	CTestInfo Info;
	char aFilenameWithDot[128];
	str_format(aFilenameWithDot, sizeof(aFilenameWithDot), "./%s", Info.m_aFilename);

	IStorage *pStorage = CreateTestStorage();
	IOHANDLE File = pStorage->OpenFile(Info.m_aFilename, IOFLAG_WRITE, IStorage::TYPE_SAVE);
	ASSERT_TRUE(File);
	EXPECT_EQ(io_write(File, "test\n", 5), 5);
	EXPECT_FALSE(io_close(File));

	SHA256_DIGEST Sha256 = sha256("test\n", 5);
	SHA256_DIGEST WrongSha256 = sha256("", 0);

	char aFound[128];

	EXPECT_TRUE(pStorage->FindFile(Info.m_aFilename, ".", IStorage::TYPE_ALL, aFound, sizeof(aFound)));
	EXPECT_STREQ(aFound, aFilenameWithDot);

	EXPECT_TRUE(pStorage->FindFile(Info.m_aFilename, ".", IStorage::TYPE_ALL, aFound, sizeof(aFound), 0, 0x3bb935c6, 5));
	EXPECT_STREQ(aFound, aFilenameWithDot);

	EXPECT_TRUE(pStorage->FindFile(Info.m_aFilename, ".", IStorage::TYPE_ALL, aFound, sizeof(aFound), &Sha256, 0x3bb935c6, 5));
	EXPECT_STREQ(aFound, aFilenameWithDot);

	EXPECT_FALSE(pStorage->FindFile(Info.m_aFilename, ".", IStorage::TYPE_ALL, aFound, sizeof(aFound), 0, 0, 0));
	EXPECT_FALSE(pStorage->FindFile(Info.m_aFilename, ".", IStorage::TYPE_ALL, aFound, sizeof(aFound), 0, 0x3bb935c6, 0));
	EXPECT_FALSE(pStorage->FindFile(Info.m_aFilename, ".", IStorage::TYPE_ALL, aFound, sizeof(aFound), 0, 0, 5));
	EXPECT_FALSE(pStorage->FindFile(Info.m_aFilename, ".", IStorage::TYPE_ALL, aFound, sizeof(aFound), 0, 0x3bb935c5, 5));
	EXPECT_FALSE(pStorage->FindFile(Info.m_aFilename, ".", IStorage::TYPE_ALL, aFound, sizeof(aFound), 0, 0x3bb935c6, 6));

	EXPECT_FALSE(pStorage->FindFile(Info.m_aFilename, ".", IStorage::TYPE_ALL, aFound, sizeof(aFound), &WrongSha256, 0x3bb935c6, 5));
	EXPECT_FALSE(pStorage->FindFile(Info.m_aFilename, ".", IStorage::TYPE_ALL, aFound, sizeof(aFound), &SHA256_ZEROED, 0x3bb935c6, 5));

	EXPECT_TRUE(pStorage->RemoveFile(Info.m_aFilename, IStorage::TYPE_SAVE));
}

static void WriteTestDemo(IStorage *pStorage, const char *pName)
{
	char aPath[64];
	str_format(aPath, sizeof(aPath), "fc_test/%s", pName);
	IOHANDLE File = pStorage->OpenFile(aPath, IOFLAG_WRITE, IStorage::TYPE_SAVE);
	ASSERT_TRUE(File);
	EXPECT_EQ(io_write(File, "0123456789", 10), 10);
	EXPECT_FALSE(io_close(File));
}

static bool TestDemoExists(IStorage *pStorage, const char *pName)
{
	char aPath[64];
	str_format(aPath, sizeof(aPath), "fc_test/%s", pName);
	IOHANDLE File = pStorage->OpenFile(aPath, IOFLAG_READ, IStorage::TYPE_SAVE);
	if(!File)
		return false;
	io_close(File);
	return true;
}

TEST(FileCollection, RemovesOldestBySize)
{
	IStorage *pStorage = CreateTestStorage();
	ASSERT_TRUE(pStorage->CreateFolder("fc_test", IStorage::TYPE_SAVE));
	WriteTestDemo(pStorage, "DEMO_2024-01-01_00-00-01.demo");
	WriteTestDemo(pStorage, "DEMO_2024-01-01_00-00-02.demo");
	WriteTestDemo(pStorage, "DEMO_2024-01-01_00-00-03.demo");

	CFileCollection Collection;
	Collection.Init(pStorage, "fc_test", "DEMO", ".demo", 0, 15);

	EXPECT_FALSE(TestDemoExists(pStorage, "DEMO_2024-01-01_00-00-01.demo"));
	EXPECT_FALSE(TestDemoExists(pStorage, "DEMO_2024-01-01_00-00-02.demo"));
	EXPECT_TRUE(TestDemoExists(pStorage, "DEMO_2024-01-01_00-00-03.demo"));

	pStorage->RemoveFile("fc_test/DEMO_2024-01-01_00-00-03.demo", IStorage::TYPE_SAVE);
}

