#include "CacheManager.h"
#include "MediaDownloadService.h"

#include <knownfolders.h>
#include <shlobj.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cwctype>
#include <cstdint>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>

namespace
{
class ScopedHandle
{
public:
    ScopedHandle() = default;
    explicit ScopedHandle(HANDLE handle) : handle_(handle) {}
    ~ScopedHandle()
    {
        Reset();
    }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    HANDLE Get() const
    {
        return handle_;
    }

    HANDLE* Put()
    {
        Reset();
        return &handle_;
    }

    HANDLE Release()
    {
        HANDLE handle = handle_;
        handle_ = nullptr;
        return handle;
    }

    void Reset(HANDLE handle = nullptr)
    {
        if (handle_ && handle_ != INVALID_HANDLE_VALUE)
        {
            CloseHandle(handle_);
        }
        handle_ = handle;
    }

private:
    HANDLE handle_ = nullptr;
};

std::wstring ToLower(std::wstring value)
{
    std::transform(
        value.begin(),
        value.end(),
        value.begin(),
        [](wchar_t ch)
        {
            return static_cast<wchar_t>(std::towlower(ch));
        });
    return value;
}

bool StartsWithHttp(const std::wstring& url)
{
    const std::wstring lower = ToLower(url);
    return lower.rfind(L"https://", 0) == 0 || lower.rfind(L"http://", 0) == 0;
}

std::wstring UrlPathAndQuery(const std::wstring& url)
{
    const size_t scheme = url.find(L"://");
    const size_t hostStart = scheme == std::wstring::npos ? 0 : scheme + 3;
    const size_t pathStart = url.find(L'/', hostStart);
    if (pathStart == std::wstring::npos)
    {
        return L"/";
    }

    const size_t fragmentStart = url.find(L'#', pathStart);
    return ToLower(url.substr(pathStart, fragmentStart == std::wstring::npos ? std::wstring::npos : fragmentStart - pathStart));
}

std::wstring UrlPathOnly(const std::wstring& url)
{
    std::wstring path = UrlPathAndQuery(url);
    const size_t queryStart = path.find(L'?');
    if (queryStart != std::wstring::npos)
    {
        path.resize(queryStart);
    }
    while (path.size() > 1 && path.back() == L'/')
    {
        path.pop_back();
    }
    return path;
}

std::vector<std::wstring> UrlPathSegments(const std::wstring& url)
{
    const std::wstring path = UrlPathOnly(url);
    std::vector<std::wstring> segments;
    size_t position = 0;
    while (position < path.size())
    {
        while (position < path.size() && path[position] == L'/')
        {
            ++position;
        }
        const size_t start = position;
        while (position < path.size() && path[position] != L'/')
        {
            ++position;
        }
        if (position > start)
        {
            segments.push_back(path.substr(start, position - start));
        }
    }
    return segments;
}

bool UrlQueryHasParameter(const std::wstring& url, const std::wstring& parameterName)
{
    const std::wstring pathAndQuery = UrlPathAndQuery(url);
    const size_t queryStart = pathAndQuery.find(L'?');
    if (queryStart == std::wstring::npos)
    {
        return false;
    }

    const std::wstring query = L"&" + pathAndQuery.substr(queryStart + 1);
    return query.find(L"&" + ToLower(parameterName) + L"=") != std::wstring::npos;
}

std::optional<std::filesystem::path> FindOnPath(const std::wstring& executableName)
{
    std::array<wchar_t, 32768> buffer {};
    const DWORD length = SearchPathW(
        nullptr,
        executableName.c_str(),
        nullptr,
        static_cast<DWORD>(buffer.size()),
        buffer.data(),
        nullptr);

    if (length == 0 || length >= buffer.size())
    {
        return std::nullopt;
    }

    return std::filesystem::path(buffer.data());
}

std::filesystem::path ExecutableDirectory()
{
    std::array<wchar_t, MAX_PATH> buffer {};
    DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size())
    {
        return std::filesystem::current_path();
    }

    return std::filesystem::path(buffer.data()).parent_path();
}

std::optional<std::filesystem::path> FindBesideExecutable(const std::vector<std::filesystem::path>& relativePaths)
{
    const std::filesystem::path executableDirectory = ExecutableDirectory();
    for (const std::filesystem::path& relativePath : relativePaths)
    {
        std::filesystem::path candidate = executableDirectory / relativePath;
        if (std::filesystem::exists(candidate))
        {
            return candidate;
        }
    }

    return std::nullopt;
}

std::wstring QuoteProcessArgument(const std::wstring& argument)
{
    if (argument.empty())
    {
        return L"\"\"";
    }

    const bool needsQuotes = argument.find_first_of(L" \t\n\v\"") != std::wstring::npos;
    if (!needsQuotes)
    {
        return argument;
    }

    std::wstring quoted = L"\"";
    size_t backslashes = 0;
    for (wchar_t ch : argument)
    {
        if (ch == L'\\')
        {
            ++backslashes;
            continue;
        }

        if (ch == L'"')
        {
            quoted.append(backslashes * 2 + 1, L'\\');
            quoted.push_back(ch);
            backslashes = 0;
            continue;
        }

        quoted.append(backslashes, L'\\');
        backslashes = 0;
        quoted.push_back(ch);
    }

    quoted.append(backslashes * 2, L'\\');
    quoted.push_back(L'"');
    return quoted;
}

std::wstring BuildCommandLine(const std::filesystem::path& executable, const std::vector<std::wstring>& arguments)
{
    std::wstring commandLine = QuoteProcessArgument(executable.wstring());
    for (const std::wstring& argument : arguments)
    {
        commandLine.push_back(L' ');
        commandLine += QuoteProcessArgument(argument);
    }
    return commandLine;
}

std::wstring BytesToWide(const std::string& bytes)
{
    if (bytes.empty())
    {
        return {};
    }

    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    UINT codePage = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (length == 0)
    {
        codePage = CP_ACP;
        flags = 0;
        length = MultiByteToWideChar(codePage, flags, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    }

    if (length == 0)
    {
        return {};
    }

    std::wstring result(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(codePage, flags, bytes.data(), static_cast<int>(bytes.size()), result.data(), length);
    return result;
}

std::optional<unsigned int> HexDigitValue(wchar_t ch);
std::optional<unsigned int> ParseJsonUnicodeEscape(const std::wstring& json, size_t position);
void AppendJsonCodePoint(std::wstring& value, unsigned int codePoint);

std::optional<std::wstring> JsonStringValue(const std::wstring& json, const std::wstring& key)
{
    const std::wstring token = L"\"" + key + L"\"";
    size_t position = json.find(token);
    if (position == std::wstring::npos)
    {
        return std::nullopt;
    }

    position = json.find(L':', position + token.size());
    if (position == std::wstring::npos)
    {
        return std::nullopt;
    }

    ++position;
    while (position < json.size() && std::iswspace(json[position]))
    {
        ++position;
    }

    if (position >= json.size() || json[position] != L'"')
    {
        return std::nullopt;
    }

    ++position;
    std::wstring value;
    while (position < json.size())
    {
        const wchar_t ch = json[position++];
        if (ch == L'"')
        {
            return value;
        }
        if (ch == L'\\' && position < json.size())
        {
            const wchar_t escaped = json[position++];
            switch (escaped)
            {
            case L'"':
            case L'\\':
            case L'/':
                value.push_back(escaped);
                break;
            case L'n':
                value.push_back(L'\n');
                break;
            case L'r':
                value.push_back(L'\r');
                break;
            case L't':
                value.push_back(L'\t');
                break;
            case L'u':
            {
                const auto codeUnit = ParseJsonUnicodeEscape(json, position);
                if (!codeUnit)
                {
                    value.push_back(escaped);
                    break;
                }
                position += 4;

                if (*codeUnit >= 0xD800 && *codeUnit <= 0xDBFF &&
                    position + 6 <= json.size() &&
                    json[position] == L'\\' &&
                    json[position + 1] == L'u')
                {
                    const auto lowSurrogate = ParseJsonUnicodeEscape(json, position + 2);
                    if (lowSurrogate && *lowSurrogate >= 0xDC00 && *lowSurrogate <= 0xDFFF)
                    {
                        const unsigned int codePoint =
                            0x10000 +
                            ((*codeUnit - 0xD800) << 10) +
                            (*lowSurrogate - 0xDC00);
                        AppendJsonCodePoint(value, codePoint);
                        position += 6;
                        break;
                    }
                }

                AppendJsonCodePoint(value, *codeUnit);
                break;
            }
            default:
                value.push_back(escaped);
                break;
            }
            continue;
        }
        value.push_back(ch);
    }

    return std::nullopt;
}

std::optional<unsigned int> HexDigitValue(wchar_t ch)
{
    if (ch >= L'0' && ch <= L'9')
    {
        return static_cast<unsigned int>(ch - L'0');
    }
    if (ch >= L'a' && ch <= L'f')
    {
        return static_cast<unsigned int>(ch - L'a' + 10);
    }
    if (ch >= L'A' && ch <= L'F')
    {
        return static_cast<unsigned int>(ch - L'A' + 10);
    }
    return std::nullopt;
}

std::optional<unsigned int> ParseJsonUnicodeEscape(const std::wstring& json, size_t position)
{
    if (position + 4 > json.size())
    {
        return std::nullopt;
    }

    unsigned int value = 0;
    for (size_t index = 0; index < 4; ++index)
    {
        const auto digit = HexDigitValue(json[position + index]);
        if (!digit)
        {
            return std::nullopt;
        }
        value = (value << 4) | *digit;
    }
    return value;
}

void AppendJsonCodePoint(std::wstring& value, unsigned int codePoint)
{
    if (codePoint <= 0xFFFF)
    {
        value.push_back(static_cast<wchar_t>(codePoint));
        return;
    }

    codePoint -= 0x10000;
    value.push_back(static_cast<wchar_t>(0xD800 + ((codePoint >> 10) & 0x3FF)));
    value.push_back(static_cast<wchar_t>(0xDC00 + (codePoint & 0x3FF)));
}

std::optional<double> JsonNumberValue(const std::wstring& json, const std::wstring& key)
{
    const std::wstring token = L"\"" + key + L"\"";
    size_t position = json.find(token);
    if (position == std::wstring::npos)
    {
        return std::nullopt;
    }

    position = json.find(L':', position + token.size());
    if (position == std::wstring::npos)
    {
        return std::nullopt;
    }

    ++position;
    while (position < json.size() && std::iswspace(json[position]))
    {
        ++position;
    }

    size_t end = position;
    while (end < json.size() && (std::iswdigit(json[end]) || json[end] == L'.'))
    {
        ++end;
    }

    if (end == position)
    {
        return std::nullopt;
    }

    try
    {
        return std::stod(json.substr(position, end - position));
    }
    catch (...)
    {
        return std::nullopt;
    }
}

std::wstring TrimCopy(std::wstring value)
{
    while (!value.empty() && std::iswspace(value.front()))
    {
        value.erase(value.begin());
    }
    while (!value.empty() && std::iswspace(value.back()))
    {
        value.pop_back();
    }
    return value;
}

std::wstring CleanExternalToolOutput(std::wstring value)
{
    for (wchar_t& ch : value)
    {
        if (ch == L'\r' || ch == L'\n' || ch == L'\t')
        {
            ch = L' ';
        }
    }

    std::wstring condensed;
    bool previousWasSpace = false;
    for (wchar_t ch : value)
    {
        if (std::iswspace(ch))
        {
            if (!previousWasSpace)
            {
                condensed.push_back(L' ');
            }
            previousWasSpace = true;
        }
        else
        {
            condensed.push_back(ch);
            previousWasSpace = false;
        }
    }

    condensed = TrimCopy(condensed);
    while (condensed.size() >= 4 && ToLower(condensed.substr(condensed.size() - 4)) == L"null")
    {
        condensed.resize(condensed.size() - 4);
        condensed = TrimCopy(condensed);
    }
    return condensed;
}

std::wstring ShortenExternalToolMessage(std::wstring value)
{
    value = CleanExternalToolOutput(value);
    constexpr size_t kMaximumMessageLength = 420;
    if (value.size() > kMaximumMessageLength)
    {
        value.resize(kMaximumMessageLength - 3);
        value += L"...";
    }
    return value;
}

std::wstring FriendlyExternalToolMessage(
    const std::wstring& output,
    const std::wstring& fallbackMessage)
{
    std::wstring normalized = output;
    std::replace(normalized.begin(), normalized.end(), L'\r', L'\n');

    std::wistringstream stream(normalized);
    std::wstring line;
    std::wstring lastError;
    std::wstring lastWarning;
    std::wstring lastUsefulLine;
    while (std::getline(stream, line))
    {
        const std::wstring cleaned = CleanExternalToolOutput(line);
        if (cleaned.empty())
        {
            continue;
        }

        const std::wstring lower = ToLower(cleaned);
        const size_t errorPosition = lower.rfind(L"error:");
        if (errorPosition != std::wstring::npos)
        {
            lastError = ShortenExternalToolMessage(cleaned.substr(errorPosition + 6));
            continue;
        }

        const size_t warningPosition = lower.rfind(L"warning:");
        if (warningPosition != std::wstring::npos)
        {
            lastWarning = ShortenExternalToolMessage(cleaned.substr(warningPosition + 8));
            continue;
        }

        if (lower.rfind(L"[download]", 0) != 0 &&
            lower.rfind(L"[youtube]", 0) != 0 &&
            lower.rfind(L"[soundcloud]", 0) != 0)
        {
            lastUsefulLine = ShortenExternalToolMessage(cleaned);
        }
    }

    if (!lastError.empty())
    {
        return lastError;
    }
    if (!lastWarning.empty())
    {
        return lastWarning;
    }
    if (!lastUsefulLine.empty())
    {
        return lastUsefulLine;
    }
    return fallbackMessage;
}

std::wstring BpmLabel(double value)
{
    if (value <= 0.0)
    {
        return {};
    }

    const int rounded = static_cast<int>(value + 0.5);
    return rounded > 0 ? std::to_wstring(rounded) : std::wstring {};
}

std::optional<std::wstring> FirstJsonStringOrNumberValue(const std::wstring& json, const std::vector<std::wstring>& keys)
{
    for (const std::wstring& key : keys)
    {
        if (auto value = JsonStringValue(json, key))
        {
            std::wstring trimmed = TrimCopy(*value);
            if (!trimmed.empty())
            {
                return trimmed;
            }
        }
        if (auto value = JsonNumberValue(json, key))
        {
            std::wstring label = BpmLabel(*value);
            if (!label.empty())
            {
                return label;
            }
        }
    }
    return std::nullopt;
}

using MetadataJson = nlohmann::json;

// yt-dlp writes a single JSON line. Authenticated requests can also emit
// diagnostics on stderr, which shares the process pipe with stdout.
MetadataJson ReadMetadata(const std::wstring& output)
{
    size_t start = 0;
    while ((start = output.find_first_not_of(L" \t\r\n", start)) != std::wstring::npos)
    {
        const auto end = output.find_first_of(L"\r\n", start);
        if (output[start] == L'{')
        {
            const auto last = end == std::wstring::npos ? output.end() : output.begin() + end;
            auto value = MetadataJson::parse(output.begin() + start, last, nullptr, false);
            if (value.is_object()) return value;
        }
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    return {};
}

std::wstring MetadataText(const MetadataJson& object, const char* key)
{
    const auto field = object.find(key);
    return field != object.end() && field->is_string()
        ? BytesToWide(field->get_ref<const std::string&>()) : std::wstring {};
}

bool LooksLikeCollectionMetadata(const MetadataJson& data)
{
    const auto type = ToLower(MetadataText(data, "_type"));
    const auto extractor = ToLower(MetadataText(data, "extractor_key"));
    return type == L"playlist" || type == L"multi_video" || type == L"channel" || type == L"url" ||
        extractor.find(L"playlist") != std::wstring::npos || extractor.find(L"tab") != std::wstring::npos ||
        extractor.find(L"user") != std::wstring::npos || extractor.find(L"set") != std::wstring::npos ||
        data.contains("entries");
}

bool IsCacheableMetadata(const MetadataJson& data)
{
    const auto liveStatus = MetadataText(data, "live_status");
    const auto live = data.find("is_live");
    const auto upcoming = data.find("is_upcoming");
    const auto age = data.find("age_limit");
    return MetadataText(data, "availability") == L"public" &&
        (liveStatus.empty() || liveStatus == L"not_live" || liveStatus == L"was_live") &&
        (live == data.end() || *live == false) && (upcoming == data.end() || *upcoming == false) &&
        (age == data.end() || *age == 0);
}

std::wstring DurationLabel(double secondsValue)
{
    const int totalSeconds = std::max(0, static_cast<int>(secondsValue + 0.5));
    const int hours = totalSeconds / 3600;
    const int minutes = (totalSeconds % 3600) / 60;
    const int seconds = totalSeconds % 60;

    wchar_t buffer[32] {};
    if (hours > 0)
    {
        swprintf_s(buffer, L"%d:%02d:%02d", hours, minutes, seconds);
    }
    else
    {
        swprintf_s(buffer, L"%d:%02d", minutes, seconds);
    }
    return buffer;
}

std::wstring FirstHttpLine(const std::wstring& text)
{
    size_t position = 0;
    while (position < text.size())
    {
        size_t end = text.find_first_of(L"\r\n", position);
        if (end == std::wstring::npos)
        {
            end = text.size();
        }

        std::wstring line = TrimCopy(text.substr(position, end - position));
        if (StartsWithHttp(line))
        {
            return line;
        }

        position = end + 1;
    }
    return {};
}

std::filesystem::path TemporaryPathWithExtension(const std::wstring& extension)
{
    std::filesystem::path directory = CacheManager::AudioAnalysisTemporaryRoot();
    std::error_code directoryError;
    std::filesystem::create_directories(directory, directoryError);
    if (directoryError) directory = std::filesystem::temp_directory_path();

    const std::wstring baseName =
        L"analysis-" +
        std::to_wstring(GetCurrentProcessId()) +
        L"_" +
        std::to_wstring(GetTickCount64());

    for (int index = 0; index < 100; ++index)
    {
        std::filesystem::path candidate = directory / (baseName + L"_" + std::to_wstring(index) + extension);
        if (!std::filesystem::exists(candidate))
        {
            return candidate;
        }
    }

    return directory / (baseName + extension);
}

std::filesystem::path TemporaryRawAudioPath()
{
    return TemporaryPathWithExtension(L".raw");
}

std::filesystem::path TemporaryWavAudioPath()
{
    return TemporaryPathWithExtension(L".wav");
}

std::filesystem::path TemporaryJsonPath()
{
    return TemporaryPathWithExtension(L".json");
}

std::vector<float> ReadPcm16Mono(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        return {};
    }

    input.seekg(0, std::ios::end);
    const std::streamoff length = input.tellg();
    input.seekg(0, std::ios::beg);
    if (length <= 1)
    {
        return {};
    }

    std::vector<char> bytes(static_cast<size_t>(length));
    input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    const size_t bytesRead = static_cast<size_t>(input.gcount());
    const size_t sampleCount = bytesRead / 2;

    std::vector<float> samples;
    samples.reserve(sampleCount);
    for (size_t index = 0; index < sampleCount; ++index)
    {
        const auto low = static_cast<unsigned char>(bytes[index * 2]);
        const auto high = static_cast<unsigned char>(bytes[index * 2 + 1]);
        const auto value = static_cast<int16_t>(low | (high << 8));
        samples.push_back(static_cast<float>(value) / 32768.0f);
    }

    return samples;
}

std::wstring ReadTextFileWide(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        return {};
    }

    input.seekg(0, std::ios::end);
    const std::streamoff length = input.tellg();
    input.seekg(0, std::ios::beg);
    if (length <= 0)
    {
        return {};
    }

    std::string bytes(static_cast<size_t>(length), '\0');
    input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    bytes.resize(static_cast<size_t>(input.gcount()));
    return BytesToWide(bytes);
}

std::optional<std::wstring> JsonObjectValue(const std::wstring& json, const std::wstring& key)
{
    const std::wstring token = L"\"" + key + L"\"";
    size_t position = json.find(token);
    if (position == std::wstring::npos)
    {
        return std::nullopt;
    }

    position = json.find(L':', position + token.size());
    if (position == std::wstring::npos)
    {
        return std::nullopt;
    }

    ++position;
    while (position < json.size() && std::iswspace(json[position]))
    {
        ++position;
    }

    if (position >= json.size() || json[position] != L'{')
    {
        return std::nullopt;
    }

    const size_t objectStart = position;
    int depth = 0;
    bool inString = false;
    bool escaped = false;
    while (position < json.size())
    {
        const wchar_t ch = json[position++];
        if (inString)
        {
            if (escaped)
            {
                escaped = false;
            }
            else if (ch == L'\\')
            {
                escaped = true;
            }
            else if (ch == L'"')
            {
                inString = false;
            }
            continue;
        }

        if (ch == L'"')
        {
            inString = true;
        }
        else if (ch == L'{')
        {
            ++depth;
        }
        else if (ch == L'}')
        {
            --depth;
            if (depth == 0)
            {
                return json.substr(objectStart, position - objectStart);
            }
        }
    }

    return std::nullopt;
}

std::optional<double> EstimateBpmCore(const std::vector<float>& samples, int sampleRate)
{
    if (samples.size() < static_cast<size_t>(sampleRate * 8))
    {
        return std::nullopt;
    }

    constexpr int frameSize = 1024;
    constexpr int hopSize = 512;
    const size_t frameCount = samples.size() > frameSize ? (samples.size() - frameSize) / hopSize : 0;
    if (frameCount < 32)
    {
        return std::nullopt;
    }

    std::vector<double> energy(frameCount, 0.0);
    for (size_t frame = 0; frame < frameCount; ++frame)
    {
        const size_t start = frame * hopSize;
        double sum = 0.0;
        for (int offset = 0; offset < frameSize; ++offset)
        {
            const double sample = samples[start + offset];
            sum += sample * sample;
        }
        energy[frame] = std::log1p((sum / frameSize) * 1000.0);
    }

    std::vector<double> novelty(frameCount, 0.0);
    double noveltyTotal = 0.0;
    for (size_t index = 1; index < frameCount; ++index)
    {
        const double difference = energy[index] - energy[index - 1];
        if (difference > 0.0)
        {
            novelty[index] = difference;
            noveltyTotal += difference;
        }
    }

    if (noveltyTotal <= 0.001)
    {
        return std::nullopt;
    }

    std::vector<double> smoothed = novelty;
    for (size_t index = 1; index + 1 < frameCount; ++index)
    {
        smoothed[index] = (novelty[index - 1] + novelty[index] + novelty[index + 1]) / 3.0;
    }

    const double noveltyRate = static_cast<double>(sampleRate) / hopSize;
    const int minLag = std::max(1, static_cast<int>((noveltyRate * 60.0 / 220.0) + 0.5));
    const int maxLag = std::min(static_cast<int>(frameCount / 2), static_cast<int>((noveltyRate * 60.0 / 55.0) + 0.5));
    if (maxLag <= minLag)
    {
        return std::nullopt;
    }

    auto correlationAtLag = [&](int lag)
    {
        double score = 0.0;
        int count = 0;
        for (size_t index = static_cast<size_t>(lag); index < frameCount; ++index)
        {
            score += smoothed[index] * smoothed[index - lag];
            ++count;
        }
        return count > 0 ? score / count : 0.0;
    };

    int bestLag = 0;
    double bestScore = 0.0;
    for (int lag = minLag; lag <= maxLag; ++lag)
    {
        double score = correlationAtLag(lag);
        if (lag * 2 <= maxLag)
        {
            score += correlationAtLag(lag * 2) * 0.35;
        }
        if (lag / 2 >= minLag)
        {
            score += correlationAtLag(lag / 2) * 0.15;
        }

        if (score > bestScore)
        {
            bestScore = score;
            bestLag = lag;
        }
    }

    if (bestLag <= 0 || bestScore <= 0.000001)
    {
        return std::nullopt;
    }

    return 60.0 * noveltyRate / bestLag;
}

double NormalizeBpm(double bpm)
{
    while (bpm < 70.0 && bpm * 2.0 <= 220.0)
    {
        bpm *= 2.0;
    }
    while (bpm > 180.0 && bpm / 2.0 >= 55.0)
    {
        bpm /= 2.0;
    }
    return bpm;
}

std::optional<double> EstimateBpm(const std::vector<float>& samples, int sampleRate)
{
    if (samples.size() < static_cast<size_t>(sampleRate * 8))
    {
        return std::nullopt;
    }

    std::vector<double> candidates;
    if (auto fullSample = EstimateBpmCore(samples, sampleRate))
    {
        candidates.push_back(NormalizeBpm(*fullSample));
    }

    const size_t windowSize = static_cast<size_t>(sampleRate * 45);
    if (samples.size() >= windowSize + static_cast<size_t>(sampleRate * 10))
    {
        const size_t hopSize = static_cast<size_t>(sampleRate * 22);
        for (size_t start = 0; start + windowSize <= samples.size(); start += hopSize)
        {
            std::vector<float> window(samples.begin() + static_cast<std::ptrdiff_t>(start),
                                      samples.begin() + static_cast<std::ptrdiff_t>(start + windowSize));
            if (auto windowBpm = EstimateBpmCore(window, sampleRate))
            {
                candidates.push_back(NormalizeBpm(*windowBpm));
            }
        }
    }

    if (candidates.empty())
    {
        return std::nullopt;
    }

    std::sort(candidates.begin(), candidates.end());
    double median = candidates[candidates.size() / 2];
    if (candidates.size() % 2 == 0)
    {
        median = (candidates[candidates.size() / 2 - 1] + median) / 2.0;
    }
    return median;
}

std::optional<std::wstring> EstimateMusicalKey(const std::vector<float>& samples, int sampleRate)
{
    if (samples.size() < static_cast<size_t>(sampleRate * 8))
    {
        return std::nullopt;
    }

    constexpr int frameSize = 4096;
    constexpr int hopSize = 4096;
    constexpr double pi = 3.14159265358979323846;
    const size_t frameCount = samples.size() > frameSize ? (samples.size() - frameSize) / hopSize : 0;
    if (frameCount < 8)
    {
        return std::nullopt;
    }

    std::array<double, frameSize> window {};
    for (int index = 0; index < frameSize; ++index)
    {
        window[static_cast<size_t>(index)] = 0.5 - 0.5 * std::cos((2.0 * pi * index) / (frameSize - 1));
    }

    std::array<double, 12> chroma {};
    int framesUsed = 0;
    for (size_t frame = 0; frame < frameCount; ++frame)
    {
        const size_t start = frame * hopSize;
        double frameEnergy = 0.0;
        for (int offset = 0; offset < frameSize; ++offset)
        {
            const double sample = samples[start + offset];
            frameEnergy += sample * sample;
        }
        if (frameEnergy / frameSize < 0.00001)
        {
            continue;
        }

        for (int midi = 36; midi <= 84; ++midi)
        {
            const double frequency = 440.0 * std::pow(2.0, (midi - 69) / 12.0);
            const double coefficient = 2.0 * std::cos(2.0 * pi * frequency / sampleRate);
            double q1 = 0.0;
            double q2 = 0.0;
            for (int offset = 0; offset < frameSize; ++offset)
            {
                const double q0 = samples[start + offset] * window[static_cast<size_t>(offset)] + coefficient * q1 - q2;
                q2 = q1;
                q1 = q0;
            }

            const double magnitude = std::max(0.0, q1 * q1 + q2 * q2 - coefficient * q1 * q2);
            chroma[static_cast<size_t>(midi % 12)] += std::sqrt(magnitude);
        }
        ++framesUsed;
    }

    if (framesUsed < 8)
    {
        return std::nullopt;
    }

    double chromaTotal = 0.0;
    for (double value : chroma)
    {
        chromaTotal += value;
    }
    if (chromaTotal <= 0.0)
    {
        return std::nullopt;
    }

    static constexpr std::array<double, 12> majorProfile {
        6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88
    };
    static constexpr std::array<double, 12> minorProfile {
        6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17
    };
    static constexpr std::array<const wchar_t*, 12> keyNames {
        L"C", L"C#", L"D", L"Eb", L"E", L"F", L"F#", L"G", L"Ab", L"A", L"Bb", L"B"
    };

    auto scoreProfile = [&](int tonic, const std::array<double, 12>& profile)
    {
        std::array<double, 12> values {};
        double valueMean = 0.0;
        double profileMean = 0.0;
        for (int index = 0; index < 12; ++index)
        {
            values[static_cast<size_t>(index)] = std::log1p(chroma[static_cast<size_t>((tonic + index) % 12)]);
            valueMean += values[static_cast<size_t>(index)];
            profileMean += profile[static_cast<size_t>(index)];
        }
        valueMean /= 12.0;
        profileMean /= 12.0;

        double numerator = 0.0;
        double valueEnergy = 0.0;
        double profileEnergy = 0.0;
        for (int index = 0; index < 12; ++index)
        {
            const double value = values[static_cast<size_t>(index)] - valueMean;
            const double profileValue = profile[static_cast<size_t>(index)] - profileMean;
            numerator += value * profileValue;
            valueEnergy += value * value;
            profileEnergy += profileValue * profileValue;
        }

        if (valueEnergy <= 0.0 || profileEnergy <= 0.0)
        {
            return 0.0;
        }
        return numerator / std::sqrt(valueEnergy * profileEnergy);
    };

    int bestTonic = 0;
    bool bestIsMinor = false;
    double bestScore = -2.0;
    for (int tonic = 0; tonic < 12; ++tonic)
    {
        const double majorScore = scoreProfile(tonic, majorProfile);
        if (majorScore > bestScore)
        {
            bestScore = majorScore;
            bestTonic = tonic;
            bestIsMinor = false;
        }

        const double minorScore = scoreProfile(tonic, minorProfile);
        if (minorScore > bestScore)
        {
            bestScore = minorScore;
            bestTonic = tonic;
            bestIsMinor = true;
        }
    }

    if (bestScore < 0.05)
    {
        return std::nullopt;
    }

    return std::wstring(keyNames[static_cast<size_t>(bestTonic)]) + (bestIsMinor ? L" minor" : L" major");
}

struct LocalMusicAnalysis
{
    std::wstring musicalKey;
    std::wstring bpm;
    std::wstring source;
    double bpmValue = 0.0;
    double keyStrength = 0.0;
    double keyWeight = 1.0;
    int keyVotes = 0;
    int keyCandidateCount = 0;
    bool fullTrack = false;
};

struct MusicAnalysisWindow
{
    int startSeconds = 0;
    int durationSeconds = 120;
    bool fullTrack = false;
    double keyWeight = 1.0;
};

MusicAnalysisWindow ChooseMusicAnalysisWindow(double durationSeconds, bool preferFullTrack)
{
    constexpr int kFullTrackLimitSeconds = 8 * 60;
    constexpr int kEssentiaSampleSeconds = 4 * 60;
    constexpr int kFallbackSampleSeconds = 3 * 60;
    const int maxSampleSeconds = preferFullTrack ? kEssentiaSampleSeconds : kFallbackSampleSeconds;

    if (durationSeconds <= 0.0)
    {
        return { 0, maxSampleSeconds, false };
    }

    const int roundedDuration = std::max(1, static_cast<int>(durationSeconds + 0.5));
    if (preferFullTrack && roundedDuration <= kFullTrackLimitSeconds)
    {
        return { 0, roundedDuration, true };
    }

    const int sampleSeconds = std::min(maxSampleSeconds, roundedDuration);
    const int maxStart = std::max(0, roundedDuration - sampleSeconds);
    int startSeconds = 0;
    if (maxStart > 0)
    {
        const int introBuffer = roundedDuration > 180
            ? std::max(30, static_cast<int>(roundedDuration * 0.2))
            : (roundedDuration > 70 ? 10 : 0);
        startSeconds = std::min(introBuffer, maxStart);
    }

    return { startSeconds, std::max(1, sampleSeconds), false };
}

std::wstring EssentiaSourceLabel(const MusicAnalysisWindow& window)
{
    return window.fullTrack ? L"Essentia full-track analysis" : L"Essentia sample analysis";
}

void AddAnalysisWindow(
    std::vector<MusicAnalysisWindow>& windows,
    int startSeconds,
    int durationSeconds,
    int trackDurationSeconds,
    bool fullTrack,
    double keyWeight)
{
    if (durationSeconds < 20)
    {
        return;
    }

    if (trackDurationSeconds > 0)
    {
        durationSeconds = std::min(durationSeconds, trackDurationSeconds);
        startSeconds = std::clamp(startSeconds, 0, std::max(0, trackDurationSeconds - durationSeconds));
    }
    else
    {
        startSeconds = std::max(0, startSeconds);
    }

    for (const MusicAnalysisWindow& window : windows)
    {
        if (std::abs(window.startSeconds - startSeconds) <= 8 &&
            std::abs(window.durationSeconds - durationSeconds) <= 12)
        {
            return;
        }
    }

    windows.push_back({ startSeconds, std::max(20, durationSeconds), fullTrack, keyWeight });
}

std::vector<MusicAnalysisWindow> BuildEssentiaAnalysisWindows(double durationSeconds)
{
    std::vector<MusicAnalysisWindow> windows;
    if (durationSeconds <= 0.0)
    {
        AddAnalysisWindow(windows, 0, 180, 0, false, 1.0);
        return windows;
    }

    const int trackSeconds = std::max(1, static_cast<int>(durationSeconds + 0.5));
    if (trackSeconds <= 90)
    {
        AddAnalysisWindow(windows, 0, trackSeconds, trackSeconds, true, 1.2);
        return windows;
    }

    if (trackSeconds <= 300)
    {
        AddAnalysisWindow(windows, 0, trackSeconds, trackSeconds, true, 0.9);
    }

    const int sectionSeconds = trackSeconds <= 240 ? 75 : (trackSeconds <= 480 ? 90 : 120);
    const std::array<double, 4> fractions { 0.18, 0.42, 0.62, 0.76 };
    const int sectionCount = trackSeconds <= 300 ? 2 : (trackSeconds <= 480 ? 3 : 4);
    for (int index = 0; index < sectionCount; ++index)
    {
        const int start = static_cast<int>((trackSeconds * fractions[static_cast<size_t>(index)]) + 0.5);
        const double weight = index == 0 ? 1.0 : (index == 1 ? 1.25 : 1.1);
        AddAnalysisWindow(windows, start, sectionSeconds, trackSeconds, false, weight);
    }

    return windows;
}

std::wstring FormatEssentiaKey(const std::wstring& key, const std::wstring& scale)
{
    std::wstring cleanKey = TrimCopy(key);
    std::wstring cleanScale = ToLower(TrimCopy(scale));
    if (cleanKey.empty() || ToLower(cleanKey) == L"none")
    {
        return {};
    }
    if (cleanScale.empty() || cleanScale == L"none")
    {
        return cleanKey;
    }
    return cleanKey + L" " + cleanScale;
}

std::optional<LocalMusicAnalysis> ParseEssentiaMusicJson(const std::wstring& json)
{
    if (json.empty())
    {
        return std::nullopt;
    }

    LocalMusicAnalysis analysis;
    if (auto rhythm = JsonObjectValue(json, L"rhythm"))
    {
        if (auto bpm = JsonNumberValue(*rhythm, L"bpm"))
        {
            analysis.bpmValue = *bpm;
            analysis.bpm = BpmLabel(*bpm);
        }
    }
    if (analysis.bpm.empty())
    {
        if (auto bpm = JsonNumberValue(json, L"rhythm.bpm"))
        {
            analysis.bpmValue = *bpm;
            analysis.bpm = BpmLabel(*bpm);
        }
        else if (auto bpmValue = FirstJsonStringOrNumberValue(json, { L"bpm" }))
        {
            analysis.bpm = *bpmValue;
        }
    }

    if (auto tonal = JsonObjectValue(json, L"tonal"))
    {
        std::wstring bestKey;
        const std::array<std::wstring, 4> keyAlgorithms {
            L"key_edma",
            L"key_krumhansl",
            L"key_temperley",
            L"key"
        };

        struct KeyCandidate
        {
            std::wstring label;
            double strength = 0.0;
            size_t preference = 0;
        };
        std::vector<KeyCandidate> candidates;

        for (size_t index = 0; index < keyAlgorithms.size(); ++index)
        {
            const std::wstring& algorithm = keyAlgorithms[index];
            if (auto keyObject = JsonObjectValue(*tonal, algorithm))
            {
                const std::wstring key = JsonStringValue(*keyObject, L"key").value_or(L"");
                const std::wstring scale = JsonStringValue(*keyObject, L"scale").value_or(L"");
                const double strength = JsonNumberValue(*keyObject, L"strength").value_or(0.0);
                const std::wstring label = FormatEssentiaKey(key, scale);
                if (!label.empty())
                {
                    candidates.push_back({ label, std::max(0.0, strength), index });
                }
            }
        }

        int bestVotes = 0;
        double bestStrength = -1.0;
        size_t bestPreference = keyAlgorithms.size();
        for (const KeyCandidate& candidate : candidates)
        {
            const std::wstring normalizedLabel = ToLower(candidate.label);
            int votes = 0;
            double totalStrength = 0.0;
            size_t preference = keyAlgorithms.size();
            for (const KeyCandidate& other : candidates)
            {
                if (ToLower(other.label) == normalizedLabel)
                {
                    ++votes;
                    totalStrength += other.strength;
                    preference = std::min(preference, other.preference);
                }
            }

            if (votes > bestVotes ||
                (votes == bestVotes && preference < bestPreference) ||
                (votes == bestVotes && preference == bestPreference && totalStrength > bestStrength))
            {
                bestVotes = votes;
                bestStrength = totalStrength;
                bestPreference = preference;
                bestKey = candidate.label;
            }
        }

        if (bestKey.empty())
        {
            const std::wstring key = JsonStringValue(*tonal, L"chords_key").value_or(L"");
            const std::wstring scale = JsonStringValue(*tonal, L"chords_scale").value_or(L"");
            bestKey = FormatEssentiaKey(key, scale);
            if (!bestKey.empty())
            {
                bestVotes = 1;
                bestStrength = 0.35;
            }
        }

        analysis.musicalKey = bestKey;
        analysis.keyVotes = bestKey.empty() ? 0 : bestVotes;
        analysis.keyStrength = bestKey.empty() ? 0.0 : std::max(0.0, bestStrength);
        analysis.keyCandidateCount = static_cast<int>(candidates.size());
    }

    if (analysis.bpm.empty() && analysis.musicalKey.empty())
    {
        return std::nullopt;
    }

    analysis.source = L"Essentia analysis";
    return analysis;
}

std::optional<int> KeyNameToSemitone(std::wstring keyName)
{
    keyName = ToLower(TrimCopy(keyName));
    if (keyName == L"c" || keyName == L"b#") return 0;
    if (keyName == L"c#" || keyName == L"db") return 1;
    if (keyName == L"d") return 2;
    if (keyName == L"d#" || keyName == L"eb") return 3;
    if (keyName == L"e" || keyName == L"fb") return 4;
    if (keyName == L"f" || keyName == L"e#") return 5;
    if (keyName == L"f#" || keyName == L"gb") return 6;
    if (keyName == L"g") return 7;
    if (keyName == L"g#" || keyName == L"ab") return 8;
    if (keyName == L"a") return 9;
    if (keyName == L"a#" || keyName == L"bb") return 10;
    if (keyName == L"b" || keyName == L"cb") return 11;
    return std::nullopt;
}

struct ParsedKeyLabel
{
    int semitone = 0;
    bool minor = false;
};

std::optional<ParsedKeyLabel> ParseKeyLabel(const std::wstring& label)
{
    const std::wstring trimmed = TrimCopy(label);
    const std::wstring lower = ToLower(trimmed);
    const bool isMinor = lower.find(L"minor") != std::wstring::npos;
    const bool isMajor = lower.find(L"major") != std::wstring::npos;
    if (!isMinor && !isMajor)
    {
        return std::nullopt;
    }

    const size_t separator = trimmed.find(L' ');
    const std::wstring keyName = separator == std::wstring::npos ? trimmed : trimmed.substr(0, separator);
    if (auto semitone = KeyNameToSemitone(keyName))
    {
        return ParsedKeyLabel { *semitone, isMinor };
    }
    return std::nullopt;
}

bool AreRelativeKeys(const std::wstring& left, const std::wstring& right)
{
    const auto first = ParseKeyLabel(left);
    const auto second = ParseKeyLabel(right);
    if (!first || !second || first->minor == second->minor)
    {
        return false;
    }

    if (!first->minor)
    {
        return second->semitone == ((first->semitone + 9) % 12);
    }
    return second->semitone == ((first->semitone + 3) % 12);
}

struct KeyVoteSummary
{
    std::wstring label;
    double score = 0.0;
    int sections = 0;
};

std::wstring ConfidenceLabel(const KeyVoteSummary& best, double secondScore, int totalSections)
{
    const double ratio = secondScore > 0.0 ? best.score / secondScore : 99.0;
    if (best.sections >= std::max(2, totalSections - 1) && ratio >= 1.35)
    {
        return L"high confidence";
    }
    if (best.sections >= 2 || ratio >= 1.2)
    {
        return L"medium confidence";
    }
    return L"low confidence";
}

std::optional<LocalMusicAnalysis> CombineEssentiaAnalyses(const std::vector<LocalMusicAnalysis>& analyses)
{
    if (analyses.empty())
    {
        return std::nullopt;
    }

    LocalMusicAnalysis combined;
    std::vector<double> bpms;
    std::map<std::wstring, KeyVoteSummary> keyVotes;

    for (const LocalMusicAnalysis& analysis : analyses)
    {
        if (analysis.bpmValue > 0.0)
        {
            bpms.push_back(NormalizeBpm(analysis.bpmValue));
        }

        if (!analysis.musicalKey.empty())
        {
            const std::wstring normalizedKey = ToLower(analysis.musicalKey);
            KeyVoteSummary& vote = keyVotes[normalizedKey];
            if (vote.label.empty())
            {
                vote.label = analysis.musicalKey;
            }

            const double agreementBonus = std::min(3, std::max(1, analysis.keyVotes)) * 0.18;
            const double strengthBonus = std::min(2.0, std::max(0.0, analysis.keyStrength)) * 0.22;
            vote.score += analysis.keyWeight * (1.0 + agreementBonus + strengthBonus);
            ++vote.sections;
        }
    }

    if (!bpms.empty())
    {
        std::sort(bpms.begin(), bpms.end());
        double bpm = bpms[bpms.size() / 2];
        if (bpms.size() % 2 == 0)
        {
            bpm = (bpms[bpms.size() / 2 - 1] + bpm) / 2.0;
        }
        combined.bpmValue = bpm;
        combined.bpm = BpmLabel(bpm);
    }

    std::vector<KeyVoteSummary> sortedKeys;
    for (const auto& [_, vote] : keyVotes)
    {
        sortedKeys.push_back(vote);
    }
    std::sort(
        sortedKeys.begin(),
        sortedKeys.end(),
        [](const KeyVoteSummary& left, const KeyVoteSummary& right)
        {
            if (std::abs(left.score - right.score) > 0.0001)
            {
                return left.score > right.score;
            }
            return left.sections > right.sections;
        });

    std::wstring confidence = L"BPM only";
    if (!sortedKeys.empty())
    {
        const KeyVoteSummary& best = sortedKeys.front();
        const double secondScore = sortedKeys.size() > 1 ? sortedKeys[1].score : 0.0;
        bool relativeAmbiguity = false;
        if (sortedKeys.size() > 1 &&
            sortedKeys[1].score >= best.score * 0.72 &&
            AreRelativeKeys(best.label, sortedKeys[1].label))
        {
            relativeAmbiguity = true;
        }

        if (relativeAmbiguity)
        {
            combined.musicalKey = best.label + L" / " + sortedKeys[1].label;
            confidence = L"relative key ambiguity";
        }
        else
        {
            combined.musicalKey = best.label;
            confidence = ConfidenceLabel(best, secondScore, static_cast<int>(analyses.size()));
        }
    }

    if (combined.bpm.empty() && combined.musicalKey.empty())
    {
        return std::nullopt;
    }

    combined.source = L"Essentia deep scan: " + confidence +
        L" (" + std::to_wstring(analyses.size()) + L" passes)";
    return combined;
}

std::optional<LocalMusicAnalysis> AnalyzeMusicWithEssentia(
    const std::wstring& streamUrl,
    const ExternalToolStatus& tools,
    const ProcessRunner& processRunner,
    const std::atomic_bool& cancelRequested,
    int sampleStart,
    int sampleSeconds,
    const std::wstring& sourceLabel,
    double keyWeight,
    bool fullTrack)
{
    if (!tools.essentiaFound || cancelRequested.load())
    {
        return std::nullopt;
    }

    const std::filesystem::path wavPath = TemporaryWavAudioPath();
    const std::filesystem::path jsonPath = TemporaryJsonPath();
    ProcessResult ffmpegResult = processRunner.Run(
        tools.ffmpegPath,
        {
            L"-y",
            L"-nostdin",
            L"-hide_banner",
            L"-loglevel",
            L"error",
            L"-ss",
            std::to_wstring(sampleStart),
            L"-i",
            streamUrl,
            L"-t",
            std::to_wstring(sampleSeconds),
            L"-vn",
            L"-ac",
            L"2",
            L"-ar",
            L"44100",
            wavPath.wstring()
        },
        cancelRequested,
        nullptr);

    if (!ffmpegResult.cancelled && ffmpegResult.exitCode == 0)
    {
        const ProcessResult essentiaResult = processRunner.Run(
            tools.essentiaPath,
            {
                wavPath.wstring(),
                jsonPath.wstring()
            },
            cancelRequested,
            nullptr);

        if (!essentiaResult.cancelled && essentiaResult.exitCode == 0)
        {
            std::wstring json = ReadTextFileWide(jsonPath);
            std::error_code cleanupError;
            std::filesystem::remove(wavPath, cleanupError);
            std::filesystem::remove(jsonPath, cleanupError);
            auto analysis = ParseEssentiaMusicJson(json);
            if (analysis && !sourceLabel.empty())
            {
                analysis->source = sourceLabel;
            }
            if (analysis)
            {
                analysis->keyWeight = keyWeight;
                analysis->fullTrack = fullTrack;
            }
            return analysis;
        }
    }

    std::error_code cleanupError;
    std::filesystem::remove(wavPath, cleanupError);
    std::filesystem::remove(jsonPath, cleanupError);
    return std::nullopt;
}

std::optional<LocalMusicAnalysis> AnalyzeMusicWithEssentiaDeepScan(
    const std::wstring& streamUrl,
    const ExternalToolStatus& tools,
    const ProcessRunner& processRunner,
    const std::atomic_bool& cancelRequested,
    double durationSeconds)
{
    if (!tools.essentiaFound || cancelRequested.load())
    {
        return std::nullopt;
    }

    const std::vector<MusicAnalysisWindow> windows = BuildEssentiaAnalysisWindows(durationSeconds);
    std::vector<LocalMusicAnalysis> analyses;
    for (const MusicAnalysisWindow& window : windows)
    {
        if (cancelRequested.load())
        {
            return std::nullopt;
        }

        if (auto analysis = AnalyzeMusicWithEssentia(
            streamUrl,
            tools,
            processRunner,
            cancelRequested,
            window.startSeconds,
            window.durationSeconds,
            EssentiaSourceLabel(window),
            window.keyWeight,
            window.fullTrack))
        {
            analyses.push_back(*analysis);
        }
    }

    return CombineEssentiaAnalyses(analyses);
}

void AppendJavascriptRuntimeArguments(
    std::vector<std::wstring>& arguments,
    const ExternalToolStatus& tools)
{
    if (!tools.quickJsFound || tools.quickJsPath.empty())
    {
        return;
    }

    arguments.push_back(L"--js-runtimes");
    arguments.push_back(L"quickjs:" + tools.quickJsPath.wstring());
}

std::optional<LocalMusicAnalysis> AnalyzeMusicFromAudioSample(
    const std::wstring& url,
    const ExternalToolStatus& tools,
    const ProcessRunner& processRunner,
    const std::atomic_bool& cancelRequested,
    double durationSeconds,
    const MediaAuthentication& authentication)
{
    if (!tools.ytDlpFound || !tools.ffmpegFound || cancelRequested.load())
    {
        return std::nullopt;
    }

    std::vector<std::wstring> streamArguments {
        L"--no-warnings",
        L"--no-playlist",
        L"-f",
        L"ba/bestaudio",
        L"--get-url"
    };
    AppendJavascriptRuntimeArguments(streamArguments, tools);
    AppendMediaAuthenticationArguments(streamArguments, url, authentication);
    streamArguments.push_back(url);

    const ProcessResult streamResult = processRunner.Run(
        tools.ytDlpPath,
        streamArguments,
        cancelRequested,
        nullptr);
    if (streamResult.cancelled || streamResult.exitCode != 0)
    {
        return std::nullopt;
    }

    const std::wstring streamUrl = FirstHttpLine(streamResult.output);
    if (streamUrl.empty())
    {
        return std::nullopt;
    }

    if (auto essentiaAnalysis = AnalyzeMusicWithEssentiaDeepScan(
        streamUrl,
        tools,
        processRunner,
        cancelRequested,
        durationSeconds))
    {
        return essentiaAnalysis;
    }

    const MusicAnalysisWindow fallbackWindow = ChooseMusicAnalysisWindow(durationSeconds, false);
    const std::filesystem::path rawPath = TemporaryRawAudioPath();

    ProcessResult ffmpegResult = processRunner.Run(
        tools.ffmpegPath,
        {
            L"-y",
            L"-nostdin",
            L"-hide_banner",
            L"-loglevel",
            L"error",
            L"-ss",
            std::to_wstring(fallbackWindow.startSeconds),
            L"-i",
            streamUrl,
            L"-t",
            std::to_wstring(fallbackWindow.durationSeconds),
            L"-vn",
            L"-ac",
            L"1",
            L"-ar",
            L"22050",
            L"-f",
            L"s16le",
            rawPath.wstring()
        },
        cancelRequested,
        nullptr);
    if (ffmpegResult.cancelled || ffmpegResult.exitCode != 0)
    {
        std::error_code cleanupError;
        std::filesystem::remove(rawPath, cleanupError);
        return std::nullopt;
    }

    std::vector<float> samples = ReadPcm16Mono(rawPath);
    std::error_code cleanupError;
    std::filesystem::remove(rawPath, cleanupError);
    if (samples.empty() || cancelRequested.load())
    {
        return std::nullopt;
    }

    LocalMusicAnalysis analysis;
    if (auto bpm = EstimateBpm(samples, 22050))
    {
        analysis.bpm = BpmLabel(*bpm);
    }
    if (auto musicalKey = EstimateMusicalKey(samples, 22050))
    {
        analysis.musicalKey = *musicalKey;
    }

    if (analysis.bpm.empty() && analysis.musicalKey.empty())
    {
        return std::nullopt;
    }

    analysis.source = L"Built-in local estimate";
    return analysis;
}

std::wstring ExtensionFor(MediaOutputFormat format)
{
    switch (format)
    {
    case MediaOutputFormat::Mp4:
        return L".mp4";
    case MediaOutputFormat::Mp3:
        return L".mp3";
    case MediaOutputFormat::Wav:
        return L".wav";
    case MediaOutputFormat::Mov:
        return L".mov";
    }
    return L".mp4";
}

std::wstring Mp4FormatSelector(Mp4Quality quality)
{
    switch (quality)
    {
    case Mp4Quality::Best:
        return L"bv*+ba[ext=m4a]/bv*+ba/best";
    case Mp4Quality::P4320:
        return L"bv*[height<=4320]+ba[ext=m4a]/bv*[height<=4320]+ba/b[height<=4320]/best[height<=4320]";
    case Mp4Quality::P2160:
        return L"bv*[height<=2160]+ba[ext=m4a]/bv*[height<=2160]+ba/b[height<=2160]/best[height<=2160]";
    case Mp4Quality::P1440:
        return L"bv*[height<=1440]+ba[ext=m4a]/bv*[height<=1440]+ba/b[height<=1440]/best[height<=1440]";
    case Mp4Quality::P1080:
        return L"bv*[height<=1080]+ba[ext=m4a]/bv*[height<=1080]+ba/b[height<=1080]/best[height<=1080]";
    case Mp4Quality::P720:
        return L"bv*[height<=720]+ba[ext=m4a]/bv*[height<=720]+ba/b[height<=720]/best[height<=720]";
    case Mp4Quality::P480:
        return L"bv*[height<=480]+ba[ext=m4a]/bv*[height<=480]+ba/b[height<=480]/best[height<=480]";
    }
    return L"bv*+ba[ext=m4a]/bv*+ba/best";
}

std::wstring BitrateValue(Mp3Bitrate bitrate)
{
    switch (bitrate)
    {
    case Mp3Bitrate::K320:
        return L"320K";
    case Mp3Bitrate::K256:
        return L"256K";
    case Mp3Bitrate::K192:
        return L"192K";
    case Mp3Bitrate::K128:
        return L"128K";
    }
    return L"320K";
}

std::filesystem::path ResolveConflict(const std::filesystem::path& requestedPath)
{
    if (!std::filesystem::exists(requestedPath))
    {
        return requestedPath;
    }

    const std::filesystem::path directory = requestedPath.parent_path();
    const std::wstring stem = requestedPath.stem().wstring();
    const std::wstring extension = requestedPath.extension().wstring();
    for (int suffix = 1; suffix < 10000; ++suffix)
    {
        std::filesystem::path candidate = directory / (stem + L"_" + std::to_wstring(suffix) + extension);
        if (!std::filesystem::exists(candidate))
        {
            return candidate;
        }
    }

    return requestedPath;
}

bool IsVideoOutputFormat(MediaOutputFormat format)
{
    return format == MediaOutputFormat::Mp4 || format == MediaOutputFormat::Mov;
}

std::wstring ProbeValue(const std::wstring& output, const std::wstring& key)
{
    const std::wstring marker = key + L"=";
    const size_t markerPosition = output.find(marker);
    if (markerPosition == std::wstring::npos)
    {
        return {};
    }

    const size_t valueStart = markerPosition + marker.size();
    const size_t valueEnd = output.find_first_of(L"\r\n", valueStart);
    return TrimCopy(output.substr(valueStart, valueEnd - valueStart));
}

struct EditorCompatibility
{
    bool videoCompatible = false;
    bool audioCompatible = false;
};

EditorCompatibility ProbeEditorCompatibility(
    const std::filesystem::path& mediaPath,
    const ExternalToolStatus& tools,
    const ProcessRunner& processRunner,
    const std::atomic_bool& cancelRequested)
{
    EditorCompatibility compatibility;
    if (!tools.ffprobeFound || cancelRequested.load())
    {
        return compatibility;
    }

    const ProcessResult videoResult = processRunner.Run(
        tools.ffprobePath,
        {
            L"-v", L"error",
            L"-select_streams", L"v:0",
            L"-show_entries", L"stream=codec_name,pix_fmt",
            L"-of", L"default=noprint_wrappers=1",
            mediaPath.wstring()
        },
        cancelRequested,
        nullptr);

    if (!videoResult.cancelled && videoResult.exitCode == 0)
    {
        const std::wstring codec = ToLower(ProbeValue(videoResult.output, L"codec_name"));
        const std::wstring pixelFormat = ToLower(ProbeValue(videoResult.output, L"pix_fmt"));
        compatibility.videoCompatible = codec == L"h264" &&
            (pixelFormat == L"yuv420p" || pixelFormat == L"yuvj420p");
    }

    const ProcessResult audioResult = processRunner.Run(
        tools.ffprobePath,
        {
            L"-v", L"error",
            L"-select_streams", L"a:0",
            L"-show_entries", L"stream=codec_name",
            L"-of", L"default=noprint_wrappers=1",
            mediaPath.wstring()
        },
        cancelRequested,
        nullptr);

    if (!audioResult.cancelled && audioResult.exitCode == 0)
    {
        const std::wstring codec = ToLower(ProbeValue(audioResult.output, L"codec_name"));
        compatibility.audioCompatible = codec.empty() || codec == L"aac";
    }

    return compatibility;
}

void RemoveFileIfPresent(const std::filesystem::path& path)
{
    std::error_code error;
    std::filesystem::remove(path, error);
}

// Stage beside the destination for a same-volume, no-overwrite final move.
// Never guess which files in the user's download folder belong to a job.
class DownloadWorkspace
{
public:
    explicit DownloadWorkspace(const std::filesystem::path& folder)
    {
        const auto prefix = L".rex-download-" + std::to_wstring(GetCurrentProcessId()) +
            L"-" + std::to_wstring(GetTickCount64()) + L"-";
        for (int i = 0; i < 100; ++i)
        {
            auto candidate = folder / (prefix + std::to_wstring(i));
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error))
            {
                path = std::move(candidate);
                return;
            }
            if (error && error != std::errc::file_exists) return;
        }
    }
    DownloadWorkspace(const DownloadWorkspace&) = delete;
    DownloadWorkspace& operator=(const DownloadWorkspace&) = delete;
    ~DownloadWorkspace()
    {
        if (path.empty()) return;
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return;
        std::error_code error;
        for (std::filesystem::directory_iterator it(path, error), end; !error && it != end; it.increment(error))
        {
            std::error_code ignored;
            if (it->is_regular_file(ignored)) RemoveFileIfPresent(it->path());
        }
        std::filesystem::remove(path, error);
    }
    std::filesystem::path path;
};

ProcessResult ConvertToEditorCompatibleVideo(
    const std::filesystem::path& sourcePath,
    const std::filesystem::path& outputPath,
    const EditorCompatibility& compatibility,
    const std::wstring& videoEncoder,
    const ExternalToolStatus& tools,
    const ProcessRunner& processRunner,
    const std::atomic_bool& cancelRequested,
    const ProcessRunner::OutputCallback& outputCallback)
{
    std::vector<std::wstring> arguments {
        L"-hide_banner",
        L"-loglevel", L"error",
        L"-nostdin",
        L"-y",
        L"-i", sourcePath.wstring(),
        L"-map", L"0:v:0",
        L"-map", L"0:a:0?",
        L"-map_metadata", L"0",
        L"-map_chapters", L"0"
    };

    if (compatibility.videoCompatible)
    {
        arguments.insert(arguments.end(), { L"-c:v", L"copy" });
    }
    else if (videoEncoder == L"h264_nvenc")
    {
        arguments.insert(arguments.end(), {
            L"-c:v", videoEncoder,
            L"-preset", L"p4",
            L"-rc", L"vbr",
            L"-cq", L"18",
            L"-b:v", L"0",
            L"-pix_fmt", L"yuv420p"
        });
    }
    else if (videoEncoder == L"h264_qsv")
    {
        arguments.insert(arguments.end(), {
            L"-c:v", videoEncoder,
            L"-preset", L"medium",
            L"-global_quality", L"18",
            L"-pix_fmt", L"yuv420p"
        });
    }
    else if (videoEncoder == L"h264_amf")
    {
        arguments.insert(arguments.end(), {
            L"-c:v", videoEncoder,
            L"-quality", L"balanced",
            L"-rc", L"cqp",
            L"-qp_i", L"18",
            L"-qp_p", L"20",
            L"-qp_b", L"22",
            L"-pix_fmt", L"yuv420p"
        });
    }
    else
    {
        arguments.insert(arguments.end(), {
            L"-c:v", L"libx264",
            L"-preset", L"faster",
            L"-crf", L"18",
            L"-pix_fmt", L"yuv420p"
        });
    }
    arguments.insert(arguments.end(), { L"-tag:v", L"avc1" });

    if (compatibility.audioCompatible)
    {
        arguments.insert(arguments.end(), { L"-c:a", L"copy" });
    }
    else
    {
        arguments.insert(arguments.end(), { L"-c:a", L"aac", L"-b:a", L"192k" });
    }

    arguments.insert(arguments.end(), {
        L"-progress", L"pipe:1",
        L"-nostats",
        L"-movflags", L"+faststart",
        outputPath.wstring()
    });
    return processRunner.Run(tools.ffmpegPath, arguments, cancelRequested, outputCallback);
}

void ParseProgressText(const std::wstring& text, MediaDownloadJob& job)
{
    if (text.find(L"[ExtractAudio]") != std::wstring::npos ||
        text.find(L"[Merger]") != std::wstring::npos ||
        text.find(L"ffmpeg") != std::wstring::npos)
    {
        job.status = MediaDownloadStatus::Converting;
    }
    else if (text.find(L"[download]") != std::wstring::npos)
    {
        job.status = MediaDownloadStatus::Downloading;
    }

    const size_t percentPosition = text.rfind(L'%');
    if (percentPosition != std::wstring::npos)
    {
        const size_t previousLineEnd = text.find_last_of(L"\r\n", percentPosition);
        const size_t lineStart = previousLineEnd == std::wstring::npos ? 0 : previousLineEnd + 1;
        size_t start = percentPosition;
        while (start > lineStart &&
            (std::iswdigit(text[start - 1]) || text[start - 1] == L'.' || text[start - 1] == L' '))
        {
            --start;
        }

        try
        {
            const double percent = std::stod(text.substr(start, percentPosition - start));
            job.progress = std::clamp(percent / 100.0, 0.0, 1.0);
        }
        catch (...)
        {
        }
    }

    const size_t speedMarker = text.rfind(L" at ");
    if (speedMarker != std::wstring::npos)
    {
        const size_t speedStart = speedMarker + 4;
        size_t speedEnd = text.find(L" ETA ", speedStart);
        if (speedEnd == std::wstring::npos)
        {
            speedEnd = text.find_first_of(L"\r\n", speedStart);
        }
        if (speedEnd == std::wstring::npos)
        {
            speedEnd = text.size();
        }
        if (speedEnd > speedStart)
        {
            job.speed = TrimCopy(text.substr(speedStart, speedEnd - speedStart));
        }
    }

    const size_t etaMarker = text.rfind(L" ETA ");
    if (etaMarker != std::wstring::npos)
    {
        const size_t etaStart = etaMarker + 5;
        size_t etaEnd = text.find_first_of(L"\r\n", etaStart);
        if (etaEnd == std::wstring::npos)
        {
            etaEnd = text.size();
        }
        if (etaEnd > etaStart)
        {
            job.eta = TrimCopy(text.substr(etaStart, etaEnd - etaStart));
        }
    }
}

std::wstring DurationClockLabel(double seconds)
{
    const int totalSeconds = std::max(0, static_cast<int>(std::ceil(seconds)));
    const int hours = totalSeconds / 3600;
    const int minutes = (totalSeconds / 60) % 60;
    const int remainingSeconds = totalSeconds % 60;
    auto twoDigits = [](int value)
    {
        return value < 10 ? L"0" + std::to_wstring(value) : std::to_wstring(value);
    };

    if (hours > 0)
    {
        return std::to_wstring(hours) + L":" + twoDigits(minutes) + L":" + twoDigits(remainingSeconds);
    }
    return twoDigits(totalSeconds / 60) + L":" + twoDigits(remainingSeconds);
}

void UpdateEditorConversionEta(MediaDownloadJob& job, double durationSeconds)
{
    if (durationSeconds <= 0.0 || job.speed.empty())
    {
        return;
    }

    try
    {
        const double speedMultiplier = std::stod(job.speed);
        if (speedMultiplier > 0.0 && std::isfinite(speedMultiplier))
        {
            const double completedSeconds = durationSeconds * job.progress;
            job.eta = DurationClockLabel(
                std::max(0.0, durationSeconds - completedSeconds) / speedMultiplier);
        }
    }
    catch (...)
    {
    }
}

bool ParseFfmpegProgressLine(
    const std::wstring& line,
    double durationSeconds,
    MediaDownloadJob& job)
{
    const std::wstring cleaned = TrimCopy(line);
    if (cleaned.rfind(L"out_time_us=", 0) == 0)
    {
        try
        {
            const double completedSeconds = std::stod(cleaned.substr(12)) / 1000000.0;
            if (durationSeconds > 0.0)
            {
                job.progress = std::clamp(completedSeconds / durationSeconds, 0.0, 0.999);
            }
            job.status = MediaDownloadStatus::Converting;
            UpdateEditorConversionEta(job, durationSeconds);
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    if (cleaned.rfind(L"speed=", 0) == 0)
    {
        const std::wstring speed = TrimCopy(cleaned.substr(6));
        if (!speed.empty() && ToLower(speed) != L"n/a")
        {
            job.speed = speed;
            UpdateEditorConversionEta(job, durationSeconds);
            return true;
        }
        return false;
    }

    if (cleaned == L"progress=end")
    {
        job.progress = 1.0;
        job.eta = L"00:00";
        job.status = MediaDownloadStatus::Converting;
        return true;
    }
    return false;
}

bool ConsumeFfmpegProgress(
    const std::wstring& chunk,
    std::wstring& pendingText,
    double durationSeconds,
    MediaDownloadJob& job)
{
    pendingText += chunk;
    bool changed = false;
    size_t lineEnd = pendingText.find_first_of(L"\r\n");
    while (lineEnd != std::wstring::npos)
    {
        changed = ParseFfmpegProgressLine(
            pendingText.substr(0, lineEnd),
            durationSeconds,
            job) || changed;
        const size_t nextLine = pendingText.find_first_not_of(L"\r\n", lineEnd);
        if (nextLine == std::wstring::npos)
        {
            pendingText.clear();
            break;
        }
        pendingText.erase(0, nextLine);
        lineEnd = pendingText.find_first_of(L"\r\n");
    }

    if (pendingText.size() > 8192)
    {
        pendingText.erase(0, pendingText.size() - 4096);
    }
    return changed;
}

std::wstring JoinMissingToolsMessage(const ExternalToolStatus& tools)
{
    std::wstring message;
    if (!tools.ytDlpFound)
    {
        message += L"yt-dlp";
    }
    if (!tools.ffmpegFound)
    {
        if (!message.empty())
        {
            message += L" and ";
        }
        message += L"FFmpeg";
    }
    if (!message.empty())
    {
        message += L" must be installed and available on PATH.";
    }
    return message;
}
}

MediaPlatform SupportedPlatformRegistry::DetectPlatform(const std::wstring& url)
{
    const std::wstring host = MediaUrlHost(url);
    if (host == L"youtube.com" || host == L"www.youtube.com" || host == L"m.youtube.com" ||
        host == L"music.youtube.com" || host == L"youtu.be" || host == L"www.youtu.be")
    {
        return MediaPlatform::YouTube;
    }

    if (host == L"soundcloud.com" || host == L"www.soundcloud.com" ||
        host == L"m.soundcloud.com" || host == L"on.soundcloud.com")
    {
        return MediaPlatform::SoundCloud;
    }

    return MediaPlatform::Unknown;
}

bool SupportedPlatformRegistry::IsSupportedUrl(const std::wstring& url)
{
    return DetectPlatform(url) != MediaPlatform::Unknown;
}

bool SupportedPlatformRegistry::IsLikelyDirectMediaUrl(const std::wstring& url)
{
    const MediaPlatform platform = DetectPlatform(url);
    if (platform == MediaPlatform::Unknown)
    {
        return false;
    }

    const std::wstring lower = ToLower(url);
    const std::wstring path = UrlPathOnly(url);
    const std::vector<std::wstring> segments = UrlPathSegments(url);

    if (platform == MediaPlatform::YouTube)
    {
        if (lower.find(L"youtu.be/") != std::wstring::npos)
        {
            return !segments.empty();
        }
        if (path == L"/watch")
        {
            return UrlQueryHasParameter(url, L"v");
        }
        if (!segments.empty() &&
            (segments[0] == L"shorts" || segments[0] == L"live" || segments[0] == L"embed"))
        {
            return segments.size() >= 2 && !segments[1].empty();
        }
        return false;
    }

    if (platform == MediaPlatform::SoundCloud)
    {
        if (segments.size() < 2)
        {
            return false;
        }

        const std::wstring& section = segments[1];
        if (section == L"sets" ||
            section == L"albums" ||
            section == L"tracks" ||
            section == L"likes" ||
            section == L"reposts" ||
            section == L"popular-tracks")
        {
            return false;
        }

        return true;
    }

    return false;
}

std::wstring SupportedPlatformRegistry::PlatformLabel(MediaPlatform platform)
{
    switch (platform)
    {
    case MediaPlatform::YouTube:
        return L"YouTube";
    case MediaPlatform::SoundCloud:
        return L"SoundCloud";
    case MediaPlatform::Unknown:
        break;
    }
    return L"Unknown";
}

ExternalToolStatus ExternalToolService::CheckTools() const
{
    ExternalToolStatus status;
    if (const auto ytDlp = FindBesideExecutable({ L"tools\\yt-dlp.exe", L"yt-dlp.exe" }))
    {
        status.ytDlpFound = true;
        status.ytDlpPath = *ytDlp;
    }
    else if (const auto ytDlpOnPath = FindOnPath(L"yt-dlp.exe"))
    {
        status.ytDlpFound = true;
        status.ytDlpPath = *ytDlpOnPath;
    }
    else if (const auto ytDlpNoExtension = FindOnPath(L"yt-dlp"))
    {
        status.ytDlpFound = true;
        status.ytDlpPath = *ytDlpNoExtension;
    }

    if (const auto quickJs = FindBesideExecutable({ L"tools\\qjs.exe", L"qjs.exe" }))
    {
        status.quickJsFound = true;
        status.quickJsPath = *quickJs;
    }
    else if (const auto quickJsOnPath = FindOnPath(L"qjs.exe"))
    {
        status.quickJsFound = true;
        status.quickJsPath = *quickJsOnPath;
    }
    else if (const auto quickJsNoExtension = FindOnPath(L"qjs"))
    {
        status.quickJsFound = true;
        status.quickJsPath = *quickJsNoExtension;
    }

    if (const auto ffmpeg = FindBesideExecutable({ L"tools\\ffmpeg\\bin\\ffmpeg.exe", L"tools\\ffmpeg.exe", L"ffmpeg.exe" }))
    {
        status.ffmpegFound = true;
        status.ffmpegPath = *ffmpeg;
    }
    else if (const auto ffmpegOnPath = FindOnPath(L"ffmpeg.exe"))
    {
        status.ffmpegFound = true;
        status.ffmpegPath = *ffmpegOnPath;
    }
    else if (const auto ffmpegNoExtension = FindOnPath(L"ffmpeg"))
    {
        status.ffmpegFound = true;
        status.ffmpegPath = *ffmpegNoExtension;
    }

    if (const auto ffprobe = FindBesideExecutable({ L"tools\\ffmpeg\\bin\\ffprobe.exe", L"tools\\ffprobe.exe", L"ffprobe.exe" }))
    {
        status.ffprobeFound = true;
        status.ffprobePath = *ffprobe;
    }
    else if (const auto ffprobeOnPath = FindOnPath(L"ffprobe.exe"))
    {
        status.ffprobeFound = true;
        status.ffprobePath = *ffprobeOnPath;
    }
    else if (const auto ffprobeNoExtension = FindOnPath(L"ffprobe"))
    {
        status.ffprobeFound = true;
        status.ffprobePath = *ffprobeNoExtension;
    }

    if (const auto essentia = FindBesideExecutable({
        L"tools\\essentia_streaming_extractor_music.exe",
        L"tools\\essentia\\essentia_streaming_extractor_music.exe",
        L"essentia_streaming_extractor_music.exe"
    }))
    {
        status.essentiaFound = true;
        status.essentiaPath = *essentia;
    }
    else if (const auto essentiaOnPath = FindOnPath(L"essentia_streaming_extractor_music.exe"))
    {
        status.essentiaFound = true;
        status.essentiaPath = *essentiaOnPath;
    }
    else if (const auto essentiaNoExtension = FindOnPath(L"essentia_streaming_extractor_music"))
    {
        status.essentiaFound = true;
        status.essentiaPath = *essentiaNoExtension;
    }

    return status;
}

std::filesystem::path ExternalToolService::DefaultDownloadsFolder()
{
    PWSTR path = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DEFAULT, nullptr, &path)) && path)
    {
        std::filesystem::path downloads = path;
        CoTaskMemFree(path);
        return downloads;
    }

    wchar_t userProfile[MAX_PATH] {};
    const DWORD length = GetEnvironmentVariableW(L"USERPROFILE", userProfile, static_cast<DWORD>(std::size(userProfile)));
    if (length > 0 && length < std::size(userProfile))
    {
        return std::filesystem::path(userProfile) / L"Downloads";
    }

    return std::filesystem::current_path();
}

ProcessResult ProcessRunner::Run(
    const std::filesystem::path& executable,
    const std::vector<std::wstring>& arguments,
    const std::atomic_bool& cancelRequested,
    const OutputCallback& outputCallback) const
{
    ProcessResult result;
    if (cancelRequested.load())
    {
        result.cancelled = true;
        return result;
    }

    SECURITY_ATTRIBUTES securityAttributes {};
    securityAttributes.nLength = sizeof(securityAttributes);
    securityAttributes.bInheritHandle = TRUE;

    ScopedHandle readPipe;
    ScopedHandle writePipe;
    if (!CreatePipe(readPipe.Put(), writePipe.Put(), &securityAttributes, 0))
    {
        result.output = L"Could not create process pipe.";
        return result;
    }
    SetHandleInformation(readPipe.Get(), HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW startupInfo {};
    startupInfo.cb = sizeof(startupInfo);
    startupInfo.dwFlags = STARTF_USESTDHANDLES;
    startupInfo.hStdOutput = writePipe.Get();
    startupInfo.hStdError = writePipe.Get();
    startupInfo.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION processInformation {};
    std::wstring commandLine = BuildCommandLine(executable, arguments);

    ScopedHandle processJob(CreateJobObjectW(nullptr, nullptr));
    if (processJob.Get())
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jobLimits {};
        jobLimits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(
                processJob.Get(),
                JobObjectExtendedLimitInformation,
                &jobLimits,
                sizeof(jobLimits)))
        {
            processJob.Reset();
        }
    }

    const BOOL created = CreateProcessW(
        executable.c_str(),
        commandLine.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED,
        nullptr,
        nullptr,
        &startupInfo,
        &processInformation);

    writePipe.Reset();

    if (!created)
    {
        result.output = L"Could not start external tool.";
        return result;
    }

    ScopedHandle process(processInformation.hProcess);
    ScopedHandle thread(processInformation.hThread);
    const bool processAssignedToJob = processJob.Get() &&
        AssignProcessToJobObject(processJob.Get(), process.Get());

    if (ResumeThread(thread.Get()) == static_cast<DWORD>(-1))
    {
        if (processAssignedToJob)
        {
            TerminateJobObject(processJob.Get(), ERROR_CANCELLED);
        }
        else
        {
            TerminateProcess(process.Get(), ERROR_CANCELLED);
        }
        result.output = L"Could not start external tool.";
        return result;
    }

    std::array<char, 16384> buffer {};
    std::string pending;
    const auto consume = [&](DWORD count)
    {
        pending.append(buffer.data(), count);
        // A pipe read can end partway through a UTF-8 character.
        size_t end = pending.size();
        if (count && end)
        {
            size_t start = end - 1;
            while (start && end - start < 4 && (pending[start] & 0xc0) == 0x80) --start;
            const auto lead = static_cast<unsigned char>(pending[start]);
            const size_t length = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
            if (end - start < length) end = start;
        }
        if (!end) return;
        const auto chunk = BytesToWide(pending.substr(0, end));
        pending.erase(0, end);
        result.output += chunk;
        if (outputCallback)
        {
            outputCallback(chunk);
            if (result.output.size() > 2 * DiagnosticLimit)
                result.output.erase(0, result.output.size() - DiagnosticLimit);
        }
    };
    bool processRunning = true;
    bool cancellationSent = false;
    while (processRunning)
    {
        if (cancelRequested.load() && !cancellationSent)
        {
            if (processAssignedToJob)
            {
                TerminateJobObject(processJob.Get(), ERROR_CANCELLED);
            }
            else
            {
                TerminateProcess(process.Get(), ERROR_CANCELLED);
            }
            cancellationSent = true;
            result.cancelled = true;
        }

        DWORD available = 0;
        while (PeekNamedPipe(readPipe.Get(), nullptr, 0, nullptr, &available, nullptr) && available > 0)
        {
            DWORD bytesRead = 0;
            const DWORD bytesToRead = std::min<DWORD>(available, static_cast<DWORD>(buffer.size()));
            if (!ReadFile(readPipe.Get(), buffer.data(), bytesToRead, &bytesRead, nullptr) || bytesRead == 0)
            {
                break;
            }

            consume(bytesRead);
            if (!cancellationSent && cancelRequested.load()) break;
            available = 0;
        }

        if (!cancellationSent && cancelRequested.load()) continue;
        const DWORD waitResult = WaitForSingleObject(process.Get(), 50);
        processRunning = waitResult == WAIT_TIMEOUT;
    }

    DWORD bytesRead = 0;
    while (ReadFile(readPipe.Get(), buffer.data(), static_cast<DWORD>(buffer.size()), &bytesRead, nullptr) && bytesRead > 0)
    {
        consume(bytesRead);
    }
    consume(0);
    if (outputCallback && result.output.size() > DiagnosticLimit)
        result.output.erase(0, result.output.size() - DiagnosticLimit);

    GetExitCodeProcess(process.Get(), &result.exitCode);
    if (result.cancelled)
    {
        result.exitCode = 1;
    }
    return result;
}

std::optional<MediaDownloadJob> MediaMetadataService::Analyze(
    const std::wstring& url,
    const ExternalToolStatus& tools,
    const std::atomic_bool& cancelRequested,
    std::wstring& errorMessage,
    const MediaAuthentication& authentication,
    MediaAuthenticationError& authenticationError) const
{
    authenticationError = MediaAuthenticationError::None;
    errorMessage.clear();
    if (!SupportedPlatformRegistry::IsSupportedUrl(url))
    {
        errorMessage = L"Unsupported URL. Please enter a YouTube or SoundCloud link.";
        return std::nullopt;
    }

    if (!SupportedPlatformRegistry::IsLikelyDirectMediaUrl(url))
    {
        errorMessage = L"That link looks like a profile, channel, playlist, or collection. Please paste a direct YouTube video or SoundCloud track link.";
        return std::nullopt;
    }

    if (!tools.ytDlpFound)
    {
        errorMessage = L"yt-dlp must be installed and available on PATH.";
        return std::nullopt;
    }

    if (cancelRequested.load())
    {
        errorMessage = L"Analysis cancelled.";
        return std::nullopt;
    }
    const bool authenticated = authentication.AppliesTo(url);
    std::error_code stampError;
    const auto stamp = std::filesystem::last_write_time(tools.ytDlpPath, stampError);
    {
        std::lock_guard<std::mutex> lock(cacheMutex_);
        const auto now = Clock::now();
        cache_.remove_if([&](const auto& item) {
            return item.expires <= now || stampError || item.extractor != tools.ytDlpPath ||
                item.modified != stamp || (authenticated && item.job.url == url);
        });
        const auto hit = std::find_if(cache_.begin(), cache_.end(), [&](const auto& item) { return item.job.url == url; });
        if (hit != cache_.end())
        {
            cache_.splice(cache_.begin(), cache_, hit);
            return cache_.front().job;
        }
    }

    std::vector<std::wstring> arguments {
        L"--dump-single-json",
        L"--skip-download",
        L"--no-warnings",
        L"--no-playlist"
    };
    AppendJavascriptRuntimeArguments(arguments, tools);
    AppendMediaAuthenticationArguments(arguments, url, authentication);
    arguments.push_back(url);

    const ProcessResult result = processRunner_.Run(tools.ytDlpPath, arguments, cancelRequested, nullptr);
    if (result.cancelled)
    {
        errorMessage = L"Analysis cancelled.";
        return std::nullopt;
    }

    if (result.exitCode != 0)
    {
        authenticationError = ClassifyMediaAuthenticationError(result.output);
        errorMessage = MediaAuthenticationFailureMessage(authenticationError, authentication.AppliesTo(url), authentication.browser);
        if (errorMessage.empty()) errorMessage = FriendlyExternalToolMessage(result.output, L"Could not analyze this URL.");
        return std::nullopt;
    }

    const auto data = ReadMetadata(result.output);
    if (!data.is_object() || data.empty())
    {
        errorMessage = L"The downloader returned invalid metadata. Try analyzing the link again.";
        return std::nullopt;
    }
    if (LooksLikeCollectionMetadata(data))
    {
        errorMessage = L"That link looks like a profile, channel, playlist, or collection. Please paste a direct YouTube video or SoundCloud track link.";
        return std::nullopt;
    }

    MediaDownloadJob job;
    job.url = url;
    if (authenticated) job.authentication = authentication;
    job.platform = SupportedPlatformRegistry::DetectPlatform(url);
    job.title = MetadataText(data, "title");
    if (job.title.empty()) job.title = L"Untitled media";
    job.uploader = MetadataText(data, "uploader");
    if (job.uploader.empty()) job.uploader = MetadataText(data, "channel");
    if (job.uploader.empty()) job.uploader = L"Unknown";
    job.thumbnailUrl = MetadataText(data, "thumbnail");
    job.duration = L"Unknown";
    const auto duration = data.find("duration");
    if (duration != data.end() && duration->is_number())
    {
        const auto seconds = duration->get<double>();
        if (seconds >= 0 && seconds < std::numeric_limits<int>::max())
        {
            job.durationSeconds = seconds;
            job.duration = DurationLabel(seconds);
        }
    }

    bool hasVideo = false;
    const auto examineFormat = [&](const MetadataJson& format) {
        const auto codec = MetadataText(format, "vcodec");
        if (codec.empty() || codec == L"none") return;
        hasVideo = true;
        const auto height = format.find("height");
        if (height != format.end() && height->is_number())
        {
            const double pixels = height->get<double>();
            if (pixels > 0 && pixels < std::numeric_limits<int>::max())
                job.maxVideoHeight = std::max(job.maxVideoHeight, static_cast<int>(pixels + 0.5));
        }
    };
    examineFormat(data);
    const auto formats = data.find("formats");
    if (formats != data.end() && formats->is_array())
        for (const auto& format : *formats) examineFormat(format);
    job.mediaType = job.platform == MediaPlatform::SoundCloud || (!hasVideo && MetadataText(data, "vcodec") == L"none")
        ? MediaType::Audio : MediaType::Video;
    if (cancelRequested.load())
    {
        errorMessage = L"Analysis cancelled.";
        return std::nullopt;
    }

    job.status = MediaDownloadStatus::Ready;
    // Keep only small public, on-demand previews. Never cache raw extractor
    // output, session data, stream URLs, or failures. Hits do not extend TTL.
    if (!authenticated && !stampError && job.durationSeconds > 0 && IsCacheableMetadata(data) &&
        url.size() + job.title.size() + job.uploader.size() + job.thumbnailUrl.size() <= 16384)
    {
        std::lock_guard<std::mutex> lock(cacheMutex_);
        cache_.remove_if([&](const auto& item) { return item.job.url == url; });
        cache_.push_front({ job, Clock::now() + lifetime_, tools.ytDlpPath, stamp });
        if (cache_.size() > 16) cache_.pop_back();
    }
    return job;
}

void MediaMetadataService::ClearCache() const
{
    std::lock_guard<std::mutex> lock(cacheMutex_);
    cache_.clear();
}

void MediaMetadataService::Invalidate(const std::wstring& url) const
{
    std::lock_guard<std::mutex> lock(cacheMutex_);
    cache_.remove_if([&](const auto& item) { return item.job.url == url; });
}

ExternalToolStatus MediaDownloadService::CheckExternalTools() const
{
    return externalToolService_.CheckTools();
}

namespace
{
struct EncoderProbe
{
    std::timed_mutex mutex;
    std::filesystem::path path;
    std::filesystem::file_time_type modified {};
    std::chrono::steady_clock::time_point expires {};
    std::wstring encoder;
};

// Download, compression and timeline export use the same FFmpeg installation.
EncoderProbe sharedProbe;
}

std::wstring ProcessRunner::SelectH264Encoder(
    const ExternalToolStatus& tools, const std::atomic_bool& cancelRequested) const
{
    if (!tools.ffmpegFound || cancelRequested.load()) return L"libx264";
    auto& probe = sharedProbe;
    std::unique_lock<std::timed_mutex> lock(probe.mutex, std::defer_lock);
    while (!lock.try_lock_for(std::chrono::milliseconds(50)))
        if (cancelRequested.load()) return L"libx264";
    if (cancelRequested.load()) return L"libx264";

    std::error_code error;
    const auto stamp = std::filesystem::last_write_time(tools.ffmpegPath, error);
    if (!error && probe.path == tools.ffmpegPath && probe.modified == stamp &&
        std::chrono::steady_clock::now() < probe.expires)
        return probe.encoder;

    std::wstring selected = L"libx264";
    for (const wchar_t* candidate : { L"h264_nvenc", L"h264_qsv", L"h264_amf" })
    {
        const auto test = Run(tools.ffmpegPath, {
            L"-hide_banner", L"-loglevel", L"error", L"-nostdin",
            L"-f", L"lavfi", L"-i", L"color=c=black:s=256x256:d=0.1",
            L"-frames:v", L"1", L"-an", L"-c:v", candidate,
            L"-pix_fmt", L"yuv420p", L"-f", L"null", L"NUL"
        }, cancelRequested, {});
        if (test.cancelled || cancelRequested.load()) return L"libx264";
        if (test.exitCode == 0)
        {
            selected = candidate;
            break;
        }
    }
    if (!error)
    {
        probe.path = tools.ffmpegPath;
        probe.modified = stamp;
        probe.encoder = selected;
        // A busy GPU can temporarily fail all probes.
        probe.expires = std::chrono::steady_clock::now() +
            (selected == L"libx264" ? std::chrono::minutes(1) : std::chrono::minutes(30));
    }
    return selected;
}

void ProcessRunner::InvalidateH264Encoder(const ExternalToolStatus& tools, const std::wstring& failedEncoder)
{
    std::lock_guard<std::timed_mutex> lock(sharedProbe.mutex);
    if (sharedProbe.path == tools.ffmpegPath && sharedProbe.encoder == failedEncoder)
        sharedProbe.expires = {};
}

std::optional<MediaDownloadJob> MediaDownloadService::Analyze(
    const std::wstring& url,
    const std::atomic_bool& cancelRequested,
    std::wstring& errorMessage,
    const MediaAuthentication& authentication,
    MediaAuthenticationError& authenticationError) const
{
    const ExternalToolStatus tools = CheckExternalTools();
    return metadataService_.Analyze(url, tools, cancelRequested, errorMessage, authentication, authenticationError);
}

MediaDownloadJob MediaDownloadService::AnalyzeMusic(
    MediaDownloadJob job,
    const std::atomic_bool& cancelRequested,
    std::wstring& errorMessage) const
{
    if (!SupportedPlatformRegistry::IsSupportedUrl(job.url) ||
        !SupportedPlatformRegistry::IsLikelyDirectMediaUrl(job.url))
    {
        job.status = MediaDownloadStatus::Ready;
        errorMessage = L"Analyze a direct YouTube video or SoundCloud track first.";
        job.errorMessage = errorMessage;
        return job;
    }

    const ExternalToolStatus tools = CheckExternalTools();
    const std::wstring missingTools = JoinMissingToolsMessage(tools);
    if (!missingTools.empty())
    {
        job.status = MediaDownloadStatus::Ready;
        errorMessage = missingTools;
        job.errorMessage = errorMessage;
        return job;
    }

    if (auto analysis = AnalyzeMusicFromAudioSample(job.url, tools, processRunner_, cancelRequested, job.durationSeconds, job.authentication))
    {
        if (!analysis->musicalKey.empty())
        {
            job.musicalKey = analysis->musicalKey;
        }
        if (!analysis->bpm.empty())
        {
            job.bpm = analysis->bpm;
        }
        job.musicMetadataSource = analysis->source.empty() ? L"Local estimate" : analysis->source;
        job.errorMessage.clear();
    }
    else
    {
        errorMessage = cancelRequested.load()
            ? L"Music analysis cancelled."
            : L"Could not estimate BPM/key from this audio.";
        job.errorMessage = errorMessage;
    }

    job.status = MediaDownloadStatus::Ready;
    return job;
}

MediaDownloadJob MediaDownloadService::Download(
    MediaDownloadJob job,
    const MediaDownloadOptions& options,
    const std::atomic_bool& cancelRequested,
    const ProgressCallback& progressCallback) const
{
    return Download(std::move(job), options, cancelRequested, progressCallback, CheckExternalTools());
}

MediaDownloadJob MediaDownloadService::Download(
    MediaDownloadJob job,
    const MediaDownloadOptions& options,
    const std::atomic_bool& cancelRequested,
    const ProgressCallback& progressCallback,
    const ExternalToolStatus& tools) const
{
    job.authenticationError = MediaAuthenticationError::None;
    const std::wstring missingTools = JoinMissingToolsMessage(tools);
    if (!missingTools.empty())
    {
        job.status = MediaDownloadStatus::Failed;
        job.errorMessage = missingTools;
        return job;
    }

    if (!SupportedPlatformRegistry::IsSupportedUrl(job.url))
    {
        job.status = MediaDownloadStatus::Failed;
        job.errorMessage = L"Unsupported URL. Please enter a YouTube or SoundCloud link.";
        return job;
    }

    if (!SupportedPlatformRegistry::IsLikelyDirectMediaUrl(job.url))
    {
        job.status = MediaDownloadStatus::Failed;
        job.errorMessage = L"That link looks like a profile, channel, playlist, or collection. Please paste a direct YouTube video or SoundCloud track link.";
        return job;
    }

    if (options.outputFolder.empty() || !std::filesystem::exists(options.outputFolder))
    {
        job.status = MediaDownloadStatus::Failed;
        job.errorMessage = L"Output folder does not exist.";
        return job;
    }

    if (IsVideoOutputFormat(options.outputFormat) &&
        job.platform == MediaPlatform::SoundCloud &&
        job.mediaType == MediaType::Audio)
    {
        job.status = MediaDownloadStatus::Failed;
        job.errorMessage = L"This source appears to be audio-only. Choose MP3 or WAV instead.";
        return job;
    }

    job.outputFormat = options.outputFormat;
    job.mp4Quality = options.mp4Quality;
    job.mp3Bitrate = options.mp3Bitrate;
    job.outputFolder = options.outputFolder;
    job.progress = 0.0;
    job.speed.clear();
    job.eta.clear();
    job.errorMessage.clear();
    job.editorCompatibilityPass = false;

    std::wstring baseName = options.customFileName.empty() ? job.title : options.customFileName;
    baseName = SanitizeFileName(baseName);
    const std::filesystem::path requestedPath = options.outputFolder / (baseName + ExtensionFor(options.outputFormat));
    job.outputFilePath = ResolveConflict(requestedPath);

    const bool movOutput = options.outputFormat == MediaOutputFormat::Mov;
    DownloadWorkspace workspace(options.outputFolder);
    if (workspace.path.empty())
    {
        job.status = MediaDownloadStatus::Failed;
        job.errorMessage = L"Could not create a temporary folder in the download destination.";
        return job;
    }
    std::filesystem::path downloadedPath = workspace.path /
        (movOutput ? std::wstring(L"media.mkv") : L"media" + ExtensionFor(options.outputFormat));
    std::wstring outputTemplate = (workspace.path / L"media.").wstring();
    // yt-dlp interprets percent signs anywhere in the template, including the folder.
    for (size_t i = 0; (i = outputTemplate.find(L'%', i)) != std::wstring::npos; i += 2)
        outputTemplate.insert(i, 1, L'%');
    outputTemplate += L"%(ext)s";

    std::vector<std::wstring> arguments {
        L"--no-playlist",
        L"--newline",
        L"--concurrent-fragments", L"4",
        L"--ffmpeg-location",
        tools.ffmpegPath.parent_path().wstring(),
        L"-o",
        outputTemplate
    };

    if (IsVideoOutputFormat(options.outputFormat))
    {
        arguments.push_back(L"-f");
        arguments.push_back(Mp4FormatSelector(options.mp4Quality));
        arguments.push_back(L"--merge-output-format");
        arguments.push_back(movOutput ? L"mkv" : L"mp4");
        arguments.push_back(L"--remux-video");
        arguments.push_back(movOutput ? L"mkv" : L"mp4");
    }
    else if (options.outputFormat == MediaOutputFormat::Mp3)
    {
        arguments.push_back(L"-x");
        arguments.push_back(L"--audio-format");
        arguments.push_back(L"mp3");
        arguments.push_back(L"--audio-quality");
        arguments.push_back(BitrateValue(options.mp3Bitrate));
    }
    else
    {
        arguments.push_back(L"-x");
        arguments.push_back(L"--audio-format");
        arguments.push_back(L"wav");
    }

    AppendJavascriptRuntimeArguments(arguments, tools);
    AppendMediaAuthenticationArguments(arguments, job.url, job.authentication);
    arguments.push_back(job.url);

    job.status = MediaDownloadStatus::Downloading;
    if (progressCallback)
    {
        progressCallback(job);
    }

    std::wstring ytDlpProgressText;
    ProcessResult result = processRunner_.Run(
        tools.ytDlpPath,
        arguments,
        cancelRequested,
        [&](const std::wstring& output)
        {
            ytDlpProgressText += output;
            const auto lastStatus = job.status;
            const auto lastProgress = job.progress;
            const auto lastSpeed = job.speed;
            const auto lastEta = job.eta;
            size_t lineStart = 0;
            size_t lineEnd = ytDlpProgressText.find_first_of(L"\r\n");
            while (lineEnd != std::wstring::npos)
            {
                if (lineEnd > lineStart)
                    ParseProgressText(ytDlpProgressText.substr(lineStart, lineEnd - lineStart), job);
                lineStart = lineEnd + 1;
                lineEnd = ytDlpProgressText.find_first_of(L"\r\n", lineStart);
            }
            ytDlpProgressText.erase(0, lineStart);

            if (ytDlpProgressText.size() > 8192)
            {
                ytDlpProgressText.erase(0, ytDlpProgressText.size() - 4096);
            }
            if (progressCallback && (lastStatus != job.status || lastProgress != job.progress ||
                lastSpeed != job.speed || lastEta != job.eta))
            {
                progressCallback(job);
            }
        });

    if (result.cancelled)
    {
        job.status = MediaDownloadStatus::Cancelled;
        job.errorMessage = L"Download cancelled.";
        return job;
    }

    if (result.exitCode != 0)
    {
        metadataService_.Invalidate(job.url);
        job.status = MediaDownloadStatus::Failed;
        job.authenticationError = ClassifyMediaAuthenticationError(result.output);
        job.errorMessage = MediaAuthenticationFailureMessage(job.authenticationError, job.authentication.AppliesTo(job.url), job.authentication.browser);
        if (job.errorMessage.empty()) job.errorMessage = FriendlyExternalToolMessage(result.output, L"Download failed.");
        return job;
    }

    if (!std::filesystem::is_regular_file(downloadedPath))
    {
        metadataService_.Invalidate(job.url);
        job.status = MediaDownloadStatus::Failed;
        job.errorMessage = L"The download finished, but the output file could not be found.";
        return job;
    }

    if (IsVideoOutputFormat(options.outputFormat) &&
        (movOutput || options.editorCompatibility))
    {
        const EditorCompatibility compatibility = ProbeEditorCompatibility(
            downloadedPath,
            tools,
            processRunner_,
            cancelRequested);

        if (cancelRequested.load())
        {
            job.status = MediaDownloadStatus::Cancelled;
            job.errorMessage = L"Download cancelled.";
            return job;
        }

        const bool requiresCompatibilityPass = movOutput ||
            !compatibility.videoCompatible ||
            !compatibility.audioCompatible;
        if (requiresCompatibilityPass)
        {
            const auto convertedPath = workspace.path / (movOutput ? L"compatible.mov" : L"compatible.mp4");

            job.status = MediaDownloadStatus::Converting;
            job.editorCompatibilityPass = true;
            job.progress = 0.0;
            job.speed.clear();
            job.eta.clear();
            if (progressCallback)
            {
                progressCallback(job);
            }

            const std::wstring selectedEncoder = compatibility.videoCompatible
                ? L"copy"
                : processRunner_.SelectH264Encoder(tools, cancelRequested);
            auto runCompatibilityPass = [&](const std::wstring& encoder)
            {
                std::wstring ffmpegProgressText;
                return ConvertToEditorCompatibleVideo(
                    downloadedPath,
                    convertedPath,
                    compatibility,
                    encoder,
                    tools,
                    processRunner_,
                    cancelRequested,
                    [&](const std::wstring& output)
                    {
                        if (ConsumeFfmpegProgress(
                            output,
                            ffmpegProgressText,
                            job.durationSeconds,
                            job) &&
                            progressCallback)
                        {
                            progressCallback(job);
                        }
                    });
            };
            ProcessResult conversionResult = runCompatibilityPass(selectedEncoder);

            const bool hardwareEncodeAttempted =
                !compatibility.videoCompatible &&
                selectedEncoder != L"libx264";
            if (hardwareEncodeAttempted &&
                !conversionResult.cancelled &&
                !cancelRequested.load() &&
                (conversionResult.exitCode != 0 || !std::filesystem::exists(convertedPath)))
            {
                ProcessRunner::InvalidateH264Encoder(tools, selectedEncoder);
                RemoveFileIfPresent(convertedPath);
                job.progress = 0.0;
                job.speed.clear();
                job.eta.clear();
                if (progressCallback)
                {
                    progressCallback(job);
                }
                conversionResult = runCompatibilityPass(L"libx264");
            }

            if (conversionResult.cancelled)
            {
                job.status = MediaDownloadStatus::Cancelled;
                job.errorMessage = L"Download cancelled.";
                return job;
            }

            if (conversionResult.exitCode != 0 || !std::filesystem::exists(convertedPath))
            {
                job.status = MediaDownloadStatus::Failed;
                job.errorMessage = FriendlyExternalToolMessage(
                    conversionResult.output,
                    L"The video downloaded, but an editor-compatible file could not be created.");
                return job;
            }

            downloadedPath = convertedPath;
        }
    }

    for (int attempt = 0; ; ++attempt)
    {
        if (cancelRequested.load())
        {
            job.status = MediaDownloadStatus::Cancelled;
            job.errorMessage = L"Download cancelled.";
            return job;
        }
        if (MoveFileExW(downloadedPath.c_str(), job.outputFilePath.c_str(), MOVEFILE_WRITE_THROUGH)) break;
        const DWORD error = GetLastError();
        if (attempt < 8 && (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS))
        {
            const auto next = ResolveConflict(requestedPath);
            if (next != job.outputFilePath)
            {
                job.outputFilePath = next;
                continue;
            }
        }
        job.status = MediaDownloadStatus::Failed;
        job.outputFilePath = downloadedPath;
        job.errorMessage = L"Could not move the finished file. It is available at " + downloadedPath.wstring();
        workspace.path.clear(); // Keep the completed file for manual recovery.
        return job;
    }

    job.progress = 1.0;
    job.speed.clear();
    job.eta.clear();
    job.status = MediaDownloadStatus::Complete;
    job.errorMessage.clear();
    return job;
}

std::wstring MediaDownloadService::FormatLabel(MediaOutputFormat format)
{
    switch (format)
    {
    case MediaOutputFormat::Mp4:
        return L"MP4";
    case MediaOutputFormat::Mp3:
        return L"MP3";
    case MediaOutputFormat::Wav:
        return L"WAV";
    case MediaOutputFormat::Mov:
        return L"MOV";
    }
    return L"MP4";
}

std::wstring MediaDownloadService::Mp4QualityLabel(Mp4Quality quality)
{
    switch (quality)
    {
    case Mp4Quality::Best:
        return L"Best available";
    case Mp4Quality::P4320:
        return L"4320p / 8K";
    case Mp4Quality::P2160:
        return L"2160p / 4K";
    case Mp4Quality::P1440:
        return L"1440p";
    case Mp4Quality::P1080:
        return L"1080p";
    case Mp4Quality::P720:
        return L"720p";
    case Mp4Quality::P480:
        return L"480p";
    }
    return L"Best available";
}

std::wstring MediaDownloadService::Mp3BitrateLabel(Mp3Bitrate bitrate)
{
    switch (bitrate)
    {
    case Mp3Bitrate::K320:
        return L"320 kbps";
    case Mp3Bitrate::K256:
        return L"256 kbps";
    case Mp3Bitrate::K192:
        return L"192 kbps";
    case Mp3Bitrate::K128:
        return L"128 kbps";
    }
    return L"320 kbps";
}

std::wstring MediaDownloadService::MediaTypeLabel(MediaType mediaType)
{
    switch (mediaType)
    {
    case MediaType::Video:
        return L"Video";
    case MediaType::Audio:
        return L"Audio";
    case MediaType::Unknown:
        break;
    }
    return L"Unknown";
}

std::wstring MediaDownloadService::StatusLabel(MediaDownloadStatus status)
{
    switch (status)
    {
    case MediaDownloadStatus::Idle:
        return L"Idle";
    case MediaDownloadStatus::Analyzing:
        return L"Analyzing";
    case MediaDownloadStatus::Ready:
        return L"Ready";
    case MediaDownloadStatus::Downloading:
        return L"Downloading";
    case MediaDownloadStatus::Converting:
        return L"Converting";
    case MediaDownloadStatus::Complete:
        return L"Complete";
    case MediaDownloadStatus::Failed:
        return L"Failed";
    case MediaDownloadStatus::Cancelled:
        return L"Cancelled";
    }
    return L"Idle";
}

std::wstring MediaDownloadService::SanitizeFileName(const std::wstring& value)
{
    std::wstring sanitized;
    for (wchar_t ch : value)
    {
        if (ch < 32 || wcschr(L"<>:\"/\\|?*", ch))
        {
            sanitized.push_back(L'_');
        }
        else
        {
            sanitized.push_back(ch);
        }
    }

    while (!sanitized.empty() && (sanitized.back() == L'.' || sanitized.back() == L' '))
    {
        sanitized.pop_back();
    }

    while (!sanitized.empty() && sanitized.front() == L' ')
    {
        sanitized.erase(sanitized.begin());
    }

    if (sanitized.empty())
    {
        sanitized = L"media";
    }

    if (sanitized.size() > 160)
    {
        sanitized.resize(160);
    }

    return sanitized;
}
