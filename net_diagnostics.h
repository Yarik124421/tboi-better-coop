#pragma once

#include <windows.h>
#include <string>

void StartNetworkDiagnostics(const wchar_t* gameFile, const wchar_t* traceDirectory,
                             bool wireTrace, HANDLE online, const std::wstring& udpProbe);
