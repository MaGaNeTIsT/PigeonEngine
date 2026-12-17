#include "FileDialogHelper.h"
#if _WINDOWS
#include <shobjidl.h>
#endif
#include <Development/EditorLogManager.h>
namespace PigeonEngine
{
#if _WINDOWS
#define FILE_DIALOG_HELPER_MAX_STRLEN 256
#endif

#if ENGINE_EDITOR_ONLY

	namespace
	{
#if _WINDOWS
		void LogFileDialogError(const EString& InMessage)
		{
			PE_LOG_ERROR(EString(PE_TEXT("[FileDialogHelper] ")) + InMessage);
		}

		void LogFileDialogWarning(const EString& InMessage)
		{
			PE_LOG_WARN(EString(PE_TEXT("[FileDialogHelper] ")) + InMessage);
		}

		EString FormatHResult(HRESULT InResult)
		{
			CHAR Buffer[32] = { 0 };
			::sprintf_s(Buffer, sizeof(Buffer), "0x%08X", static_cast<UINT32>(InResult));
			return EString(Buffer);
		}

		void ResetPathSet(PathSet* pathSet)
		{
			if (!pathSet)
			{
				return;
			}
			pathSet->buf = nullptr;
			pathSet->indices = nullptr;
			pathSet->count = 0;
		}
#endif
	}

	CHAR* GetPath(PathSet* pathSet, size_t index)
	{
		if ((!pathSet) || (!pathSet->buf) || (!pathSet->indices) || (index >= pathSet->count))
		{
			return nullptr;
		}
		return pathSet->buf + pathSet->indices[index];
	}

	void FreePathSet(PathSet* pathSet)
	{
		if (!pathSet)
		{
			return;
		}
		if (pathSet->indices)
		{
			::free(pathSet->indices);
		}
		if (pathSet->buf)
		{
			::free(pathSet->buf);
		}
		ResetPathSet(pathSet);
	}

	BOOL32 OpenDialog(const CHAR* filterList, const char* defaultPath, CHAR** outPath)
	{
#if _WINDOWS
		return OpenDialogWindows(filterList, defaultPath, outPath);
#else // _WINDOWS
		return FALSE;
#endif
	}
	BOOL32 OpenDialogMultiSelect(const CHAR* filterList, const char* defaultPath, PathSet* outPaths)
	{
#if _WINDOWS
		return OpenDialogMultiSelectWindows(filterList, defaultPath, outPaths);
#else // _WINDOWS
		return FALSE;
#endif
	}
#if _WINDOWS
	static BOOL32 CopyCharToWChar(const CHAR* inStr, WCHAR** outStr)
	{
		if ((!inStr) || (!outStr))
		{
			return FALSE;
		}
		*outStr = nullptr;
		const INT32 inStrByteCount = static_cast<INT32>(::strlen(inStr));
		const INT32 charsNeeded = ::MultiByteToWideChar(CP_UTF8, 0,
			inStr, inStrByteCount,
			NULL, 0);
		if (!charsNeeded)
		{
			return FALSE;
		}
		WCHAR* buffer = (WCHAR*)::malloc(static_cast<size_t>(charsNeeded + 1) * sizeof(WCHAR));
		if (!buffer)
		{
			return FALSE;
		}
		const INT32 ret = ::MultiByteToWideChar(CP_UTF8, 0,
			inStr, inStrByteCount,
			buffer, charsNeeded + 1);
		if (ret <= 0)
		{
			::free(buffer);
			return FALSE;
		}
		buffer[charsNeeded] = L'\0';
		*outStr = buffer;
		return TRUE;
	}

	static BOOL32 CopyWCharToChar(const WCHAR* inStr, CHAR** outStr)
	{
		if (!outStr)
		{
			return FALSE;
		}
		*outStr = nullptr;
		if (!inStr)
		{
			return FALSE;
		}
		const INT32 inStrCharacterCount = static_cast<INT32>(::wcslen(inStr));
		const INT32 bytesNeeded = ::WideCharToMultiByte(CP_UTF8, 0,
			inStr, inStrCharacterCount,
			NULL, 0, NULL, NULL);
		if (bytesNeeded <= 0)
		{
			return FALSE;
		}
		CHAR* buffer = (CHAR*)::malloc(static_cast<size_t>(bytesNeeded + 1));
		if (!buffer)
		{
			return FALSE;
		}
		const INT32 bytesWritten = ::WideCharToMultiByte(CP_UTF8, 0,
			inStr, -1,
			buffer, bytesNeeded + 1,
			NULL, NULL);
		if (bytesWritten <= 0)
		{
			::free(buffer);
			return FALSE;
		}
		buffer[bytesNeeded] = '\0';
		*outStr = buffer;
		return TRUE;
	}

	static BOOL32 SetDefaultPath(IFileDialog* dialog, const CHAR* defaultPath)
	{
		if (!dialog)
		{
			return FALSE;
		}
		if (!defaultPath || ::strlen(defaultPath) == 0)
		{
			return TRUE;
		}

		WCHAR* defaultPathW = nullptr;
		if (!CopyCharToWChar(defaultPath, &defaultPathW))
		{
			LogFileDialogWarning(EString("Could not convert the default path to UTF-16: ") + EString(defaultPath));
			return TRUE;
		}

		IShellItem* folder = nullptr;
		HRESULT result = ::SHCreateItemFromParsingName(defaultPathW, NULL, IID_PPV_ARGS(&folder));
		::free(defaultPathW);

		// Valid non results: the remembered folder no longer exists; open without it.
		if ((result == ::HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
			|| (result == ::HRESULT_FROM_WIN32(ERROR_INVALID_DRIVE)))
		{
			return TRUE;
		}
		if (!SUCCEEDED(result) || (!folder))
		{
			if (folder)
			{
				folder->Release();
			}
			LogFileDialogWarning(EString("Could not resolve the default path '") + EString(defaultPath)
				+ EString("' (") + FormatHResult(result) + EString(")."));
			return TRUE;
		}

		result = dialog->SetFolder(folder);
		folder->Release();
		if (!SUCCEEDED(result))
		{
			LogFileDialogError(EString("SetFolder failed (") + FormatHResult(result) + EString(")."));
			return FALSE;
		}
		return TRUE;
	}

	static BOOL32 AddFiltersToDialog(::IFileDialog* fileOpenDialog, const CHAR* filterList)
	{
		const WCHAR WILDCARD[] = L"*.*";
		if (!fileOpenDialog)
		{
			return FALSE;
		}
		if (!filterList || ::strlen(filterList) == 0)
		{
			return TRUE;
		}

		UINT32 filterCount = 1; /* guaranteed to have one filter on a correct, non-empty parse */
		const CHAR* p_filterList = nullptr;
		for (p_filterList = filterList; *p_filterList; ++p_filterList)
		{
			if (*p_filterList == ';')
			{
				++filterCount;
			}
		}
		if (!filterCount)
		{
			return FALSE;
		}

		COMDLG_FILTERSPEC* specList = (COMDLG_FILTERSPEC*)::malloc(sizeof(COMDLG_FILTERSPEC)
			* (static_cast<size_t>(filterCount) + 1));
		if (!specList)
		{
			LogFileDialogError(EString("Could not allocate the filter table."));
			return FALSE;
		}
		for (UINT32 Index = 0; Index < filterCount + 1; ++Index)
		{
			specList[Index].pszName = NULL;
			specList[Index].pszSpec = NULL;
		}
		auto FreeSpecList = [&]() -> void
		{
			for (UINT32 Index = 0; Index < filterCount + 1; ++Index)
			{
				if ((specList[Index].pszName) && (specList[Index].pszName != WILDCARD))
				{
					::free((void*)specList[Index].pszName);
					specList[Index].pszName = NULL;
				}
				if ((specList[Index].pszSpec) && (specList[Index].pszSpec != WILDCARD))
				{
					::free((void*)specList[Index].pszSpec);
					specList[Index].pszSpec = NULL;
				}
			}
			::free(specList);
			specList = nullptr;
		};

		size_t specIdx = 0;
		p_filterList = filterList;
		CHAR typebuf[FILE_DIALOG_HELPER_MAX_STRLEN] = { 0 };  /* one per comma or semicolon */
		CHAR* p_typebuf = typebuf;
		CHAR specbuf[FILE_DIALOG_HELPER_MAX_STRLEN] = { 0 }; /* one per semicolon */

		while (TRUE)
		{
			if ((*p_filterList == ',') || (*p_filterList == ';') || (*p_filterList == '\0'))
			{
				const size_t typeLen = ::strlen(typebuf);
				const size_t specLen = ::strlen(specbuf);
				if (specLen + typeLen + 8u >= FILE_DIALOG_HELPER_MAX_STRLEN)
				{
					LogFileDialogError(EString("Filter description is too long."));
					FreeSpecList();
					return FALSE;
				}
				if (specLen > 0u)
				{
					::strncat_s(specbuf, sizeof(specbuf), ";", _TRUNCATE);
				}
				CHAR extWildcard[FILE_DIALOG_HELPER_MAX_STRLEN] = { 0 };
				if (::sprintf_s(extWildcard, sizeof(extWildcard), "*.%s", typebuf) < 0)
				{
					LogFileDialogError(EString("Could not format a dialog filter."));
					FreeSpecList();
					return FALSE;
				}
				if (::strncat_s(specbuf, sizeof(specbuf), extWildcard, _TRUNCATE) != 0)
				{
					LogFileDialogError(EString("Filter description exceeded its buffer."));
					FreeSpecList();
					return FALSE;
				}
				p_typebuf = typebuf;
				::memset(typebuf, 0, sizeof(CHAR) * FILE_DIALOG_HELPER_MAX_STRLEN);
			}

			if ((*p_filterList == ';') || (*p_filterList == '\0'))
			{
				WCHAR* NameW = nullptr;
				WCHAR* SpecW = nullptr;
				if ((!CopyCharToWChar(specbuf, &NameW)) || (!CopyCharToWChar(specbuf, &SpecW)))
				{
					if (NameW)
					{
						::free(NameW);
					}
					if (SpecW)
					{
						::free(SpecW);
					}
					LogFileDialogError(EString("Could not convert a dialog filter to UTF-16."));
					FreeSpecList();
					return FALSE;
				}
				specList[specIdx].pszName = NameW;
				specList[specIdx].pszSpec = SpecW;
				::memset(specbuf, 0, sizeof(CHAR) * FILE_DIALOG_HELPER_MAX_STRLEN);
				++specIdx;
				if (specIdx == filterCount)
				{
					break;
				}
			}
			const BOOL32 bSeparator = ((*p_filterList == ',') || (*p_filterList == ';')
				|| (*p_filterList == '\0')) ? TRUE : FALSE;
			if (bSeparator == FALSE)
			{
				*p_typebuf = *p_filterList;
				++p_typebuf;
			}
			++p_filterList;
		}

		specList[specIdx].pszSpec = WILDCARD;
		specList[specIdx].pszName = WILDCARD;
		HRESULT result = fileOpenDialog->SetFileTypes(filterCount + 1, specList);
		if (!SUCCEEDED(result))
		{
			LogFileDialogError(EString("SetFileTypes failed (") + FormatHResult(result) + EString(")."));
			FreeSpecList();
			return FALSE;
		}
		FreeSpecList();
		return TRUE;
	}

	static size_t GetUTF8ByteCountForWChar(const WCHAR* str)
	{
		if (!str)
		{
			return 0u;
		}
		const INT32 bytesNeeded = ::WideCharToMultiByte(CP_UTF8, 0,
			str, -1,
			NULL, 0, NULL, NULL);
		return (bytesNeeded > 0) ? (static_cast<size_t>(bytesNeeded)) : 0u;
	}

	static INT32 CopyWCharToExistingCharBuffer(const WCHAR* inStr, CHAR* outPtr)
	{
		if ((!inStr) || (!outPtr))
		{
			return 0;
		}
		const INT32 bytesNeeded = static_cast<INT32>(GetUTF8ByteCountForWChar(inStr));
		if (bytesNeeded <= 0)
		{
			return 0;
		}
		/* invocation copies null term */
		return ::WideCharToMultiByte(CP_UTF8, 0,
			inStr, -1,
			outPtr, bytesNeeded,
			NULL, 0);
	}

	static BOOL32 AllocPathSet(IShellItemArray* shellItems, PathSet* pathSet)
	{
		if (!pathSet)
		{
			return FALSE;
		}
		ResetPathSet(pathSet);
		if (!shellItems)
		{
			return FALSE;
		}

		DWORD numShellItems = 0u;
		HRESULT result = shellItems->GetCount(&numShellItems);
		if (!SUCCEEDED(result))
		{
			LogFileDialogError(EString("Result list GetCount failed (") + FormatHResult(result) + EString(")."));
			return FALSE;
		}
		if (numShellItems == 0u)
		{
			LogFileDialogWarning(EString("The file dialog returned no items."));
			return FALSE;
		}

		size_t validCount = 0u;
		size_t bufSize = 0u;
		for (DWORD Index = 0u; Index < numShellItems; ++Index)
		{
			::IShellItem* shellItem = nullptr;
			result = shellItems->GetItemAt(Index, &shellItem);
			if (!SUCCEEDED(result) || (!shellItem))
			{
				LogFileDialogError(EString("Result list GetItemAt failed (") + FormatHResult(result) + EString(")."));
				if (shellItem)
				{
					shellItem->Release();
				}
				return FALSE;
			}
			SFGAOF attribs = 0u;
			result = shellItem->GetAttributes(SFGAO_FILESYSTEM, &attribs);
			if (!SUCCEEDED(result))
			{
				LogFileDialogError(EString("Result item GetAttributes failed (") + FormatHResult(result) + EString(")."));
				shellItem->Release();
				return FALSE;
			}
			if ((attribs & SFGAO_FILESYSTEM) != 0u)
			{
				LPWSTR name = nullptr;
				result = shellItem->GetDisplayName(SIGDN_FILESYSPATH, &name);
				if (!SUCCEEDED(result) || (!name))
				{
					LogFileDialogError(EString("Result item GetDisplayName failed (") + FormatHResult(result) + EString(")."));
					if (name)
					{
						::CoTaskMemFree(name);
					}
					shellItem->Release();
					return FALSE;
				}
				const size_t nameBytes = GetUTF8ByteCountForWChar(name);
				::CoTaskMemFree(name);
				if (nameBytes == 0u)
				{
					LogFileDialogError(EString("Result item path could not be encoded."));
					shellItem->Release();
					return FALSE;
				}
				bufSize += nameBytes;
				++validCount;
			}
			shellItem->Release();
		}
		if ((validCount == 0u) || (bufSize == 0u))
		{
			LogFileDialogWarning(EString("The file dialog returned no filesystem items."));
			return FALSE;
		}

		pathSet->count = validCount;
		pathSet->indices = (size_t*)::malloc(sizeof(size_t) * validCount);
		pathSet->buf = (CHAR*)::calloc(bufSize, sizeof(CHAR));
		if ((!pathSet->indices) || (!pathSet->buf))
		{
			LogFileDialogError(EString("Could not allocate the selected path set."));
			FreePathSet(pathSet);
			return FALSE;
		}

		CHAR* p_buf = pathSet->buf;
		size_t writeIndex = 0u;
		for (DWORD Index = 0u; Index < numShellItems; ++Index)
		{
			::IShellItem* shellItem = nullptr;
			result = shellItems->GetItemAt(Index, &shellItem);
			if (!SUCCEEDED(result) || (!shellItem))
			{
				LogFileDialogError(EString("Result list GetItemAt failed while filling (")
					+ FormatHResult(result) + EString(")."));
				if (shellItem)
				{
					shellItem->Release();
				}
				FreePathSet(pathSet);
				return FALSE;
			}
			SFGAOF attribs = 0u;
			result = shellItem->GetAttributes(SFGAO_FILESYSTEM, &attribs);
			if (!SUCCEEDED(result))
			{
				LogFileDialogError(EString("Result item GetAttributes failed while filling (")
					+ FormatHResult(result) + EString(")."));
				shellItem->Release();
				FreePathSet(pathSet);
				return FALSE;
			}
			if ((attribs & SFGAO_FILESYSTEM) == 0u)
			{
				shellItem->Release();
				continue;
			}
			LPWSTR name = nullptr;
			result = shellItem->GetDisplayName(SIGDN_FILESYSPATH, &name);
			if (!SUCCEEDED(result) || (!name))
			{
				LogFileDialogError(EString("Result item GetDisplayName failed while filling (")
					+ FormatHResult(result) + EString(")."));
				if (name)
				{
					::CoTaskMemFree(name);
				}
				shellItem->Release();
				FreePathSet(pathSet);
				return FALSE;
			}
			const INT32 bytesWritten = CopyWCharToExistingCharBuffer(name, p_buf);
			::CoTaskMemFree(name);
			shellItem->Release();
			if (bytesWritten <= 0)
			{
				LogFileDialogError(EString("Result item path could not be converted to UTF-8."));
				FreePathSet(pathSet);
				return FALSE;
			}
			const ptrdiff_t offset = p_buf - pathSet->buf;
			if ((offset < 0) || (writeIndex >= validCount))
			{
				LogFileDialogError(EString("Result path set index overflow."));
				FreePathSet(pathSet);
				return FALSE;
			}
			pathSet->indices[writeIndex] = static_cast<size_t>(offset);
			++writeIndex;
			p_buf += bytesWritten;
		}
		if (writeIndex != validCount)
		{
			LogFileDialogError(EString("Result path set count mismatch."));
			FreePathSet(pathSet);
			return FALSE;
		}
		return TRUE;
	}

	BOOL32 OpenDialogWindows(const CHAR* filterList, const char* defaultPath, CHAR** outPath)
	{
		if (!outPath)
		{
			return FALSE;
		}
		*outPath = nullptr;
		BOOL32 RESULT = FALSE;
		HRESULT coResult = ::CoInitializeEx(NULL, ::COINIT_APARTMENTTHREADED | ::COINIT_DISABLE_OLE1DDE);
		if (!((coResult == RPC_E_CHANGED_MODE) || SUCCEEDED(coResult)))
		{
			LogFileDialogError(EString("COM initialization failed (") + FormatHResult(coResult) + EString(")."));
			return FALSE;
		}

		::IFileOpenDialog* fileOpenDialog = nullptr;
		HRESULT result = ::CoCreateInstance(::CLSID_FileOpenDialog, NULL,
			CLSCTX_ALL, ::IID_IFileOpenDialog,
			reinterpret_cast<void**>(&fileOpenDialog));
		if (!SUCCEEDED(result) || (!fileOpenDialog))
		{
			LogFileDialogError(EString("Could not create the open dialog (") + FormatHResult(result) + EString(")."));
			goto End;
		}
		if (!AddFiltersToDialog(fileOpenDialog, filterList))
		{
			goto End;
		}
		if (!SetDefaultPath(fileOpenDialog, defaultPath))
		{
			goto End;
		}

		result = fileOpenDialog->Show(NULL);
		if (SUCCEEDED(result))
		{
			IShellItem* shellItem = nullptr;
			result = fileOpenDialog->GetResult(&shellItem);
			if (!SUCCEEDED(result) || (!shellItem))
			{
				LogFileDialogError(EString("File dialog GetResult failed (") + FormatHResult(result) + EString(")."));
				if (shellItem)
				{
					shellItem->Release();
				}
				goto End;
			}
			WCHAR* filePath = nullptr;
			result = shellItem->GetDisplayName(::SIGDN_FILESYSPATH, &filePath);
			if (!SUCCEEDED(result) || (!filePath))
			{
				LogFileDialogError(EString("Selected item GetDisplayName failed (")
					+ FormatHResult(result) + EString(")."));
				if (filePath)
				{
					::CoTaskMemFree(filePath);
				}
				shellItem->Release();
				goto End;
			}
			if (!CopyWCharToChar(filePath, outPath))
			{
				LogFileDialogError(EString("Selected path could not be converted to UTF-8."));
				::CoTaskMemFree(filePath);
				shellItem->Release();
				goto End;
			}
			::CoTaskMemFree(filePath);
			shellItem->Release();
			RESULT = TRUE;
		}
		else if (result == ::HRESULT_FROM_WIN32(ERROR_CANCELLED))
		{
			// User cancellation is not an error.
		}
		else
		{
			LogFileDialogError(EString("File open dialog failed (") + FormatHResult(result) + EString(")."));
		}

	End:
		if (fileOpenDialog)
		{
			fileOpenDialog->Release();
		}
		if (SUCCEEDED(coResult))
		{
			::CoUninitialize();
		}
		return RESULT;
	}

	BOOL32 OpenDialogMultiSelectWindows(const CHAR* filterList, const CHAR* defaultPath, PathSet* outPaths)
	{
		if (!outPaths)
		{
			return FALSE;
		}
		ResetPathSet(outPaths);
		BOOL32 RESULT = FALSE;

		HRESULT coResult = ::CoInitializeEx(NULL, ::COINIT_APARTMENTTHREADED | ::COINIT_DISABLE_OLE1DDE);
		if (!((coResult == RPC_E_CHANGED_MODE) || SUCCEEDED(coResult)))
		{
			LogFileDialogError(EString("COM initialization failed (") + FormatHResult(coResult) + EString(")."));
			return FALSE;
		}

		::IFileOpenDialog* fileOpenDialog = nullptr;
		HRESULT result = ::CoCreateInstance(::CLSID_FileOpenDialog, NULL,
			CLSCTX_ALL, ::IID_IFileOpenDialog,
			reinterpret_cast<void**>(&fileOpenDialog));
		if (!SUCCEEDED(result) || (!fileOpenDialog))
		{
			LogFileDialogError(EString("Could not create the open dialog (") + FormatHResult(result) + EString(")."));
			goto End;
		}
		if (!AddFiltersToDialog(fileOpenDialog, filterList))
		{
			goto End;
		}
		if (!SetDefaultPath(fileOpenDialog, defaultPath))
		{
			goto End;
		}

		DWORD dwFlags = 0u;
		result = fileOpenDialog->GetOptions(&dwFlags);
		if (!SUCCEEDED(result))
		{
			LogFileDialogError(EString("Open dialog GetOptions failed (") + FormatHResult(result) + EString(")."));
			goto End;
		}
		result = fileOpenDialog->SetOptions(dwFlags | ::FOS_ALLOWMULTISELECT);
		if (!SUCCEEDED(result))
		{
			LogFileDialogError(EString("Open dialog SetOptions failed (") + FormatHResult(result) + EString(")."));
			goto End;
		}

		result = fileOpenDialog->Show(NULL);
		if (SUCCEEDED(result))
		{
			IShellItemArray* shellItems = nullptr;
			result = fileOpenDialog->GetResults(&shellItems);
			if (!SUCCEEDED(result) || (!shellItems))
			{
				LogFileDialogError(EString("File dialog GetResults failed (") + FormatHResult(result) + EString(")."));
				if (shellItems)
				{
					shellItems->Release();
				}
				goto End;
			}
			if (!AllocPathSet(shellItems, outPaths))
			{
				shellItems->Release();
				ResetPathSet(outPaths);
				goto End;
			}
			shellItems->Release();
			RESULT = TRUE;
		}
		else if (result == ::HRESULT_FROM_WIN32(ERROR_CANCELLED))
		{
			// User cancellation is not an error.
		}
		else
		{
			LogFileDialogError(EString("File open dialog failed (") + FormatHResult(result) + EString(")."));
		}

	End:
		if (fileOpenDialog)
		{
			fileOpenDialog->Release();
		}
		if (SUCCEEDED(coResult))
		{
			::CoUninitialize();
		}
		return RESULT;
	}

#endif
#endif
};
