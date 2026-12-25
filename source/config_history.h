#pragma once

#include "locator.h"

#include <string>
#include <vector>

namespace rtsp_finder {

struct RtspPreset {
    std::wstring name;
    std::wstring urlTemplate;
};

struct AppConfig {
    std::vector<RtspPreset> presets;
    std::wstring defaultName;
    int selectedIndex;
    std::wstring warning;

    AppConfig();
};

struct HistoryRecord {
    std::wstring mac;
    std::wstring username;
    std::wstring password;
};

const wchar_t* DefaultConfigText();
bool EnsureAndLoadConfig(const std::wstring& path,
                         AppConfig& config,
                         std::wstring& error);
bool ValidateUrlTemplate(const std::wstring& urlTemplate);

std::string BuildRtspUrlFromTemplate(const std::wstring& urlTemplate,
                                     const std::wstring& username,
                                     const std::wstring& password,
                                     const std::wstring& ip);

bool EnsureAndLoadHistory(const std::wstring& path,
                          std::vector<HistoryRecord>& records,
                          std::wstring& error);
bool AppendHistory(const std::wstring& path,
                   const HistoryRecord& record,
                   std::vector<HistoryRecord>& records,
                   std::wstring& error);

}  // namespace rtsp_finder
