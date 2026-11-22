/* (c) Magnus Auvinen. See license.txt in the root of the distribution for more information. */
/* (c) Teeworlds Archive Project Contributors.                                               */
/* This is a modified version of Teeworlds - see license.txt for details.                    */
#include "test.h"
#include <gtest/gtest.h>

#include <base/system/fs.h>
#include <base/system/io.h>
#include <base/system/string.h>

TEST(Filesystem, CreateCloseDelete)
{
	CTestInfo Info;

	IOHANDLE File = io_open(Info.m_aFilename, IOFLAG_WRITE);
	ASSERT_TRUE(File);
	EXPECT_FALSE(io_close(File));
	EXPECT_FALSE(fs_remove(Info.m_aFilename));
}

struct CFileInfoTestData
{
	const char *m_pName;
	bool m_Found;
	long long m_Size;
};

static int FileInfoTestCallback(const CFsFileInfo *pFileInfo, int IsDir, [[maybe_unused]] int StorageType, void *pUser)
{
	CFileInfoTestData *pData = static_cast<CFileInfoTestData *>(pUser);
	if(!IsDir && str_comp(pFileInfo->m_pName, pData->m_pName) == 0)
	{
		pData->m_Found = true;
		pData->m_Size = pFileInfo->m_Size;
		return 1;
	}
	return 0;
}

TEST(Filesystem, ListFileInfoSize)
{
	CTestInfo Info;
	const char aPayload[] = "1234567";
	IOHANDLE File = io_open(Info.m_aFilename, IOFLAG_WRITE);
	ASSERT_TRUE(File);
	EXPECT_EQ(io_write(File, aPayload, sizeof(aPayload) - 1), sizeof(aPayload) - 1);
	EXPECT_FALSE(io_close(File));

	CFileInfoTestData Data = {Info.m_aFilename, false, 0};
	fs_listdir_fileinfo(".", FileInfoTestCallback, 0, &Data);
	EXPECT_TRUE(Data.m_Found);
	EXPECT_EQ(Data.m_Size, (long long)(sizeof(aPayload) - 1));

	EXPECT_FALSE(fs_remove(Info.m_aFilename));
}
