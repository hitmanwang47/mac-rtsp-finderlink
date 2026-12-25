#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif

#include "config_history.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace rtsp_finder {
namespace {

const wchar_t kDefaultPresetName[] = L"水星";
const wchar_t kDefaultTemplate[] =
    L"rtsp://[用户名]:[密码]@[ip]:554/stream1&channel=1";
const wchar_t kUsernameToken[] = L"[用户名]";
const wchar_t kPasswordToken[] = L"[密码]";
const wchar_t kIpToken[] = L"[ip]";

std::wstring FormatWindowsError(DWORD code) {
    wchar_t* buffer = NULL;
    DWORD length = FormatMessageW(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        NULL, code, 0, reinterpret_cast<LPWSTR>(&buffer), 0, NULL);
    if (length == 0 || buffer == NULL) {
        wchar_t fallback[64];
        std::swprintf(fallback, 64, L"Windows 错误 %lu",
                      static_cast<unsigned long>(code));
        return std::wstring(fallback);
    }
    std::wstring message(buffer, length);
    LocalFree(buffer);
    while (!message.empty() &&
           (message[message.size() - 1] == L'\r' ||
            message[message.size() - 1] == L'\n' ||
            message[message.size() - 1] == L' ')) {
        message.erase(message.size() - 1);
    }
    return message;
}

std::wstring Trim(const std::wstring& value) {
    size_t start = 0;
    while (start < value.size() &&
           (value[start] == L' ' || value[start] == L'\t' ||
            value[start] == L'\r' || value[start] == L'\n' ||
            value[start] == 0xFEFF)) {
        ++start;
    }
    size_t end = value.size();
    while (end > start &&
           (value[end - 1] == L' ' || value[end - 1] == L'\t' ||
            value[end - 1] == L'\r' || value[end - 1] == L'\n')) {
        --end;
    }
    return value.substr(start, end - start);
}

bool EqualsIgnoreCase(const std::wstring& left, const std::wstring& right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (size_t i = 0; i < left.size(); ++i) {
        wchar_t a = left[i];
        wchar_t b = right[i];
        if (a >= L'A' && a <= L'Z') {
            a = static_cast<wchar_t>(a - L'A' + L'a');
        }
        if (b >= L'A' && b <= L'Z') {
            b = static_cast<wchar_t>(b - L'A' + L'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

bool StartsWithIgnoreCase(const std::wstring& value,
                          const std::wstring& prefix) {
    return value.size() >= prefix.size() &&
           EqualsIgnoreCase(value.substr(0, prefix.size()), prefix);
}

std::wstring StripMatchingQuotes(const std::wstring& value) {
    if (value.size() >= 2 &&
        ((value[0] == L'"' && value[value.size() - 1] == L'"') ||
         (value[0] == L'\'' && value[value.size() - 1] == L'\''))) {
        return value.substr(1, value.size() - 2);
    }
    return value;
}

bool ReadAllBytes(const std::wstring& path,
                  std::vector<unsigned char>& bytes,
                  DWORD& errorCode) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        errorCode = GetLastError();
        return false;
    }

    LARGE_INTEGER size;
    if (!GetFileSizeEx(file, &size)) {
        errorCode = GetLastError();
        CloseHandle(file);
        return false;
    }
    if (size.QuadPart < 0 || size.QuadPart > 8 * 1024 * 1024) {
        CloseHandle(file);
        errorCode = 223;  // ERROR_FILE_TOO_LARGE
        return false;
    }

    bytes.resize(static_cast<size_t>(size.QuadPart));
    DWORD totalRead = 0;
    while (totalRead < bytes.size()) {
        DWORD read = 0;
        DWORD remaining = static_cast<DWORD>(bytes.size() - totalRead);
        if (!ReadFile(file, &bytes[totalRead], remaining, &read, NULL)) {
            errorCode = GetLastError();
            CloseHandle(file);
            return false;
        }
        if (read == 0) {
            break;
        }
        totalRead += read;
    }
    bytes.resize(totalRead);
    CloseHandle(file);
    errorCode = NO_ERROR;
    return true;
}

std::wstring DecodeBytes(const std::vector<unsigned char>& bytes) {
    if (bytes.size() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE) {
        std::wstring result;
        result.reserve((bytes.size() - 2) / 2);
        for (size_t i = 2; i + 1 < bytes.size(); i += 2) {
            result.push_back(static_cast<wchar_t>(
                bytes[i] | (static_cast<unsigned int>(bytes[i + 1]) << 8)));
        }
        return result;
    }
    if (bytes.size() >= 2 && bytes[0] == 0xFE && bytes[1] == 0xFF) {
        std::wstring result;
        result.reserve((bytes.size() - 2) / 2);
        for (size_t i = 2; i + 1 < bytes.size(); i += 2) {
            result.push_back(static_cast<wchar_t>(
                (static_cast<unsigned int>(bytes[i]) << 8) | bytes[i + 1]));
        }
        return result;
    }

    size_t offset =
        bytes.size() >= 3 && bytes[0] == 0xEF &&
                bytes[1] == 0xBB && bytes[2] == 0xBF
            ? 3
            : 0;
    if (offset >= bytes.size()) {
        return std::wstring();
    }

    const char* data = reinterpret_cast<const char*>(&bytes[offset]);
    int length = static_cast<int>(bytes.size() - offset);
    int required = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                       data, length, NULL, 0);
    UINT codePage = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (required <= 0) {
        codePage = CP_ACP;
        flags = 0;
        required = MultiByteToWideChar(codePage, flags, data, length, NULL, 0);
    }
    if (required <= 0) {
        return std::wstring();
    }

    std::wstring result(static_cast<size_t>(required), L'\0');
    MultiByteToWideChar(codePage, flags, data, length, &result[0], required);
    if (!result.empty() && result[0] == 0xFEFF) {
        result.erase(0, 1);
    }
    return result;
}

bool WriteBytesAtomic(const std::wstring& path,
                      const std::string& bytes,
                      bool utf8Bom,
                      DWORD& errorCode) {
    wchar_t suffix[48];
    std::swprintf(suffix, 48, L".%lu.tmp",
                  static_cast<unsigned long>(GetCurrentProcessId()));
    const std::wstring temporaryPath = path + suffix;
    HANDLE file = CreateFileW(temporaryPath.c_str(), GENERIC_WRITE, 0,
                              NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                              NULL);
    if (file == INVALID_HANDLE_VALUE) {
        errorCode = GetLastError();
        return false;
    }

    bool ok = true;
    DWORD written = 0;
    if (utf8Bom) {
        static const unsigned char bom[3] = {0xEF, 0xBB, 0xBF};
        ok = WriteFile(file, bom, 3, &written, NULL) && written == 3;
    }
    if (ok) {
        size_t total = 0;
        while (total < bytes.size()) {
            DWORD batch = static_cast<DWORD>(
                std::min<size_t>(bytes.size() - total, 64 * 1024));
            if (!WriteFile(file, bytes.data() + total, batch, &written, NULL) ||
                written != batch) {
                ok = false;
                break;
            }
            total += written;
        }
    }
    DWORD writeError = ok ? NO_ERROR : GetLastError();
    BOOL closeOk = CloseHandle(file);
    if (!ok) {
        DeleteFileW(temporaryPath.c_str());
        errorCode = writeError == NO_ERROR ? ERROR_WRITE_FAULT : writeError;
        return false;
    }
    if (!closeOk) {
        errorCode = GetLastError();
        DeleteFileW(temporaryPath.c_str());
        return false;
    }
    if (!MoveFileExW(temporaryPath.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        errorCode = GetLastError();
        DeleteFileW(temporaryPath.c_str());
        return false;
    }
    errorCode = NO_ERROR;
    return true;
}

bool WriteDefaultConfigIfMissing(const std::wstring& path, DWORD& errorCode) {
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        return true;
    }

    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL,
                              CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        errorCode = GetLastError();
        return errorCode == ERROR_FILE_EXISTS;
    }
    std::string utf8 = WideToUtf8(DefaultConfigText());
    static const unsigned char bom[3] = {0xEF, 0xBB, 0xBF};
    DWORD written = 0;
    bool ok = WriteFile(file, bom, 3, &written, NULL) && written == 3 &&
              WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()),
                        &written, NULL) &&
              written == utf8.size();
    DWORD writeError = ok ? NO_ERROR : GetLastError();
    BOOL closeOk = CloseHandle(file);
    if (!ok) {
        DeleteFileW(path.c_str());
        errorCode = writeError == NO_ERROR ? ERROR_WRITE_FAULT : writeError;
        return false;
    }
    if (!closeOk) {
        errorCode = GetLastError();
        return false;
    }
    errorCode = NO_ERROR;
    return true;
}

int FindPreset(const std::vector<RtspPreset>& presets,
               const std::wstring& name) {
    for (size_t i = 0; i < presets.size(); ++i) {
        if (presets[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void RemoveTrailingEmptyPresets(std::vector<RtspPreset>& presets) {
    std::vector<RtspPreset> valid;
    valid.reserve(presets.size());
    for (size_t i = 0; i < presets.size(); ++i) {
        if (!presets[i].name.empty() &&
            !presets[i].urlTemplate.empty()) {
            valid.push_back(presets[i]);
        }
    }
    presets.swap(valid);
}

bool IsReservedSection(const std::wstring& name) {
    return EqualsIgnoreCase(name, L"设置") ||
           EqualsIgnoreCase(name, L"settings");
}

std::wstring CsvEscape(const std::wstring& value) {
    bool needsQuotes = false;
    for (size_t i = 0; i < value.size(); ++i) {
        wchar_t ch = value[i];
        if (ch == L',' || ch == L'"' || ch == L'\r' || ch == L'\n') {
            needsQuotes = true;
            break;
        }
    }
    if (!needsQuotes && !value.empty() &&
        (value[0] == L' ' || value[0] == L'\t' ||
         value[value.size() - 1] == L' ' ||
         value[value.size() - 1] == L'\t')) {
        needsQuotes = true;
    }
    if (!needsQuotes) {
        return value;
    }

    std::wstring escaped;
    escaped.push_back(L'"');
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == L'"') {
            escaped.push_back(L'"');
        }
        escaped.push_back(value[i]);
    }
    escaped.push_back(L'"');
    return escaped;
}

std::vector<std::vector<std::wstring> > ParseCsv(const std::wstring& text) {
    std::vector<std::vector<std::wstring> > rows;
    std::vector<std::wstring> row;
    std::wstring field;
    bool inQuotes = false;
    bool rowStarted = false;

    for (size_t i = 0; i < text.size(); ++i) {
        wchar_t ch = text[i];
        if (inQuotes) {
            if (ch == L'"') {
                if (i + 1 < text.size() && text[i + 1] == L'"') {
                    field.push_back(L'"');
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                field.push_back(ch);
            }
            continue;
        }

        if (ch == L'"' && field.empty()) {
            inQuotes = true;
            rowStarted = true;
        } else if (ch == L',') {
            row.push_back(field);
            field.clear();
            rowStarted = true;
        } else if (ch == L'\r' || ch == L'\n') {
            if (ch == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') {
                ++i;
            }
            if (rowStarted || !field.empty() || !row.empty()) {
                row.push_back(field);
                rows.push_back(row);
            }
            row.clear();
            field.clear();
            rowStarted = false;
        } else {
            field.push_back(ch);
            rowStarted = true;
        }
    }
    if (rowStarted || !field.empty() || !row.empty()) {
        row.push_back(field);
        rows.push_back(row);
    }
    return rows;
}

std::wstring SerializeHistory(const std::vector<HistoryRecord>& records) {
    std::wstring output = L"mac,username,password\r\n";
    for (size_t i = 0; i < records.size(); ++i) {
        output += CsvEscape(records[i].mac);
        output.push_back(L',');
        output += CsvEscape(records[i].username);
        output.push_back(L',');
        output += CsvEscape(records[i].password);
        output += L"\r\n";
    }
    return output;
}

}  // namespace

AppConfig::AppConfig() : selectedIndex(-1) {}

const wchar_t* DefaultConfigText() {
    return
        L"; RTSP 格式预设\r\n"
        L"; 每个 [名称] 段是一条独立预设，可复制整段继续添加。\r\n"
        L"; 占位符必须保留：[用户名]、[密码]、[ip]\r\n"
        L"default=水星\r\n"
        L"\r\n"
        L"[水星]\r\n"
        L"url=rtsp://[用户名]:[密码]@[ip]:554/stream1&channel=1\r\n"
        L"\r\n"
        L"; 示例：海康\r\n"
        L"; [海康]\r\n"
        L"; url=rtsp://[用户名]:[密码]@[ip]:554/Streaming/Channels/101\r\n";
}

bool ValidateUrlTemplate(const std::wstring& urlTemplate) {
    std::wstring value = Trim(urlTemplate);
    if (!StartsWithIgnoreCase(value, L"rtsp://") &&
        !StartsWithIgnoreCase(value, L"rtsps://")) {
        return false;
    }
    return value.find(kUsernameToken) != std::wstring::npos &&
           value.find(kPasswordToken) != std::wstring::npos &&
           value.find(kIpToken) != std::wstring::npos;
}

bool EnsureAndLoadConfig(const std::wstring& path,
                         AppConfig& config,
                         std::wstring& error) {
    config = AppConfig();
    error.clear();

    DWORD createError = NO_ERROR;
    if (!WriteDefaultConfigIfMissing(path, createError)) {
        error = L"无法创建 config.ini：" +
                FormatWindowsError(createError);
        config.presets.push_back(
            RtspPreset{kDefaultPresetName, kDefaultTemplate});
        config.defaultName = kDefaultPresetName;
        config.selectedIndex = 0;
        return false;
    }

    std::vector<unsigned char> bytes;
    DWORD readError = NO_ERROR;
    if (!ReadAllBytes(path, bytes, readError)) {
        error = L"无法读取 config.ini：" +
                FormatWindowsError(readError);
        config.presets.push_back(
            RtspPreset{kDefaultPresetName, kDefaultTemplate});
        config.defaultName = kDefaultPresetName;
        config.selectedIndex = 0;
        return false;
    }

    std::wstring text = DecodeBytes(bytes);
    bool reservedSection = false;
    std::wstring currentSection;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find_first_of(L"\r\n", start);
        if (end == std::wstring::npos) {
            end = text.size();
        }
        std::wstring line = Trim(text.substr(start, end - start));
        if (!line.empty() && line[0] != L';' && line[0] != L'#') {
            if (line.front() == L'[' && line.back() == L']') {
                currentSection = Trim(line.substr(1, line.size() - 2));
                reservedSection = IsReservedSection(currentSection);
                if (!reservedSection && !currentSection.empty() &&
                    FindPreset(config.presets, currentSection) < 0) {
                    RtspPreset emptyPreset;
                    emptyPreset.name = currentSection;
                    config.presets.push_back(emptyPreset);
                }
            } else {
                size_t equals = line.find(L'=');
                if (equals != std::wstring::npos) {
                    std::wstring key = Trim(line.substr(0, equals));
                    std::wstring value =
                        StripMatchingQuotes(Trim(line.substr(equals + 1)));
                    if (currentSection.empty()) {
                        if (EqualsIgnoreCase(key, L"default")) {
                            config.defaultName = value;
                        }
                    } else if (!reservedSection &&
                               (EqualsIgnoreCase(key, L"url") ||
                                EqualsIgnoreCase(key, L"rtsp") ||
                                EqualsIgnoreCase(key, L"format"))) {
                        int index = FindPreset(config.presets, currentSection);
                        if (index >= 0) {
                            if (ValidateUrlTemplate(value)) {
                                config.presets[static_cast<size_t>(index)]
                                    .urlTemplate = value;
                            } else if (config.warning.empty()) {
                                config.warning =
                                    L"已忽略格式无效的预设：" +
                                    currentSection;
                            }
                        }
                    }
                }
            }
        }
        if (end == text.size()) {
            break;
        }
        if (text[end] == L'\r' && end + 1 < text.size() &&
            text[end + 1] == L'\n') {
            start = end + 2;
        } else {
            start = end + 1;
        }
    }

    RemoveTrailingEmptyPresets(config.presets);
    if (config.presets.empty()) {
        config.presets.push_back(
            RtspPreset{kDefaultPresetName, kDefaultTemplate});
        config.defaultName = kDefaultPresetName;
        config.selectedIndex = 0;
        error = L"config.ini 中没有有效预设，已使用内置水星格式。";
        return false;
    }

    int selected = FindPreset(config.presets, config.defaultName);
    if (selected < 0) {
        selected = FindPreset(config.presets, kDefaultPresetName);
    }
    if (selected < 0) {
        selected = 0;
    }
    config.selectedIndex = selected;
    return true;
}

std::string BuildRtspUrlFromTemplate(const std::wstring& urlTemplate,
                                     const std::wstring& username,
                                     const std::wstring& password,
                                     const std::wstring& ip) {
    const std::string encodedUser = PercentEncodeUserInfo(username);
    const std::string encodedPassword = PercentEncodeUserInfo(password);
    const std::string encodedIp = WideToUtf8(ip);
    const size_t usernameTokenLength = std::wstring(kUsernameToken).size();
    const size_t passwordTokenLength = std::wstring(kPasswordToken).size();
    const size_t ipTokenLength = std::wstring(kIpToken).size();

    std::string result;
    size_t position = 0;
    while (position < urlTemplate.size()) {
        size_t nextUser = urlTemplate.find(kUsernameToken, position);
        size_t nextPassword = urlTemplate.find(kPasswordToken, position);
        size_t nextIp = urlTemplate.find(kIpToken, position);
        size_t next = std::min(nextUser,
                               std::min(nextPassword, nextIp));
        if (next == std::wstring::npos) {
            result += WideToUtf8(urlTemplate.substr(position));
            break;
        }
        result += WideToUtf8(urlTemplate.substr(position, next - position));
        if (next == nextUser) {
            result += encodedUser;
            position = next + usernameTokenLength;
        } else if (next == nextPassword) {
            result += encodedPassword;
            position = next + passwordTokenLength;
        } else {
            result += encodedIp;
            position = next + ipTokenLength;
        }
    }
    return result;
}

bool EnsureAndLoadHistory(const std::wstring& path,
                          std::vector<HistoryRecord>& records,
                          std::wstring& error) {
    records.clear();
    error.clear();

    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        DWORD writeError = NO_ERROR;
        if (!WriteBytesAtomic(path, "mac,username,password\r\n",
                              true, writeError)) {
            error = L"无法创建 history.csv：" +
                    FormatWindowsError(writeError);
            return false;
        }
    }

    std::vector<unsigned char> bytes;
    DWORD readError = NO_ERROR;
    if (!ReadAllBytes(path, bytes, readError)) {
        error = L"无法读取 history.csv：" +
                FormatWindowsError(readError);
        return false;
    }
    std::wstring text = DecodeBytes(bytes);
    std::vector<std::vector<std::wstring> > rows = ParseCsv(text);
    if (!rows.empty() && !rows[0].empty() &&
        EqualsIgnoreCase(Trim(rows[0][0]), L"mac")) {
        rows.erase(rows.begin());
    }

    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].size() < 3) {
            continue;
        }
        MacAddress mac;
        if (!ParseMacAddress(rows[i][0], mac)) {
            continue;
        }
        HistoryRecord record;
        record.mac = mac.CanonicalColon();
        record.username = rows[i][1];
        record.password = rows[i][2];
        records.push_back(record);
    }
    return true;
}

bool AppendHistory(const std::wstring& path,
                   const HistoryRecord& record,
                   std::vector<HistoryRecord>& records,
                   std::wstring& error) {
    std::vector<HistoryRecord> latest;
    if (!EnsureAndLoadHistory(path, latest, error)) {
        return false;
    }

    for (std::vector<HistoryRecord>::iterator it = latest.begin();
         it != latest.end();) {
        if (it->mac == record.mac &&
            it->username == record.username &&
            it->password == record.password) {
            it = latest.erase(it);
        } else {
            ++it;
        }
    }
    latest.push_back(record);

    std::string utf8 = WideToUtf8(SerializeHistory(latest));
    DWORD writeError = NO_ERROR;
    if (!WriteBytesAtomic(path, utf8, true, writeError)) {
        error = L"无法写入 history.csv：" +
                FormatWindowsError(writeError);
        return false;
    }
    records.swap(latest);
    error.clear();
    return true;
}

}  // namespace rtsp_finder
