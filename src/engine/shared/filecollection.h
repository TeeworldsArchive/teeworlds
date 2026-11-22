/* (c) Magnus Auvinen. See license.txt in the root of the distribution for more information. */
/* (c) Teeworlds Archive Project Contributors.                                               */
/* This is a modified version of Teeworlds - see license.txt for details.                    */
#ifndef ENGINE_SHARED_FILECOLLECTION_H
#define ENGINE_SHARED_FILECOLLECTION_H

#include <base/system/debug.h>
#include <base/system/fs.h>
#include <base/system/io.h>
#include <base/system/time.h>
#include <base/tl/array.h>

class CFileCollection
{
	enum
	{
		MAX_ENTRIES = 1000,
		TIMESTAMP_LENGTH = 20, // _YYYY-MM-DD_HH-MM-SS
	};

	struct CEntry
	{
		int64 m_Timestamp;
		long long m_Size;
		char m_aFilename[IO_MAX_PATH_LENGTH];

		inline bool operator<(const CEntry &Other) const { return m_Timestamp < Other.m_Timestamp; }
	};

	array<CEntry> m_aEntries;
	int m_MaxEntries;
	long long m_MaxTotalSize;
	char m_aFileDesc[128];
	int m_FileDescLength;
	char m_aFileExt[32];
	int m_FileExtLength;
	char m_aPath[IO_MAX_PATH_LENGTH];
	IStorage *m_pStorage;

	bool IsFilenameValid(const char *pFilename, int64 *pTimestamp);
	int64 ExtractTimestamp(const char *pTimestring);
	void BuildTimestring(int64 Timestamp, char *pTimestring);

public:
	void Init(IStorage *pStorage, const char *pPath, const char *pFileDesc, const char *pFileExt, int MaxEntries, long long MaxTotalSize = 0);

	static int FilelistCallback(const CFsFileInfo *pFileInfo, int IsDir, int StorageType, void *pUser);
};

#endif
