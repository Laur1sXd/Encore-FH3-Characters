#include "fh3mod.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <windows.h>

namespace {
namespace fs = std::filesystem;

constexpr char mod_name[] = "Encore FH3 Characters";
constexpr char previous_mod_name[] = "Encore Starter Avatars";
constexpr int first_id = 16;  // 14 selectable drivers, then OD and CE.
#ifndef LINEUP_COUNT
#define LINEUP_COUNT 100
#endif
constexpr int avatar_count = LINEUP_COUNT;
constexpr uint32_t query_call = 0x143fc1b;
constexpr unsigned char stock_call[] = {0xe8, 0x80, 0x55, 0xe0, 0xfe};
constexpr uint32_t driver_call = 0x1e4a9bc;
constexpr unsigned char stock_driver_call[] = {0xe8, 0x7f, 0x6c, 0xff, 0xff};
constexpr uint32_t prepare_calls[] = {0x1927e8d, 0x192ac24};
constexpr unsigned char stock_prepare_calls[][5] = {{0xe8, 0x0e, 0x60, 0x52, 0x00}, {0xe8, 0x77, 0x32, 0x52, 0x00}};
constexpr uint32_t warmup_calls[] = {0x1e4df44, 0x1e4e0a7};
constexpr unsigned char stock_warmup_calls[][5] = {{0xe8, 0xf7, 0x36, 0xff, 0xff}, {0xe8, 0x94, 0x35, 0xff, 0xff}};
constexpr uint32_t warmup_count = 0x1e4df06;
constexpr unsigned char stock_warmup_count[] = {0x49, 0x8b, 0xc7, 0x48, 0xc1, 0xe8, 0x3f, 0x4c, 0x03, 0xf8};
constexpr unsigned char limited_warmup_count[] = {0x41, 0xbf, first_id, 0, 0, 0, 0x90, 0x90, 0x90, 0x90};
constexpr uint32_t warmup_mode = 0x4fa2cd4;
constexpr uint32_t cinematic_identity_call = 0x604e26;
constexpr unsigned char stock_cinematic_identity_call[] = {0xe8, 0x45, 0x73, 0xff, 0xff};
constexpr uint32_t profile_sex_call = 0x5fbd13;
constexpr unsigned char stock_profile_sex_call[] = {0xe8, 0x98, 0xda, 0xab, 0x00};
constexpr uint32_t race_opponent_requests[] = {0xcec8a0, 0xceacb0};
constexpr unsigned char stock_race_requests[][6] = {
    {0x48, 0x89, 0x4c, 0x24, 0x08, 0x55}, {0x48, 0x8b, 0xc4, 0x41, 0x56, 0x48},
};
constexpr char portrait_folder[] = "UI/Textures/Anthem/CharacterCustomisation/CharacterHeadshots";
constexpr char query[] =
    "SELECT * FROM PlayerCharacters ORDER BY "
    "CASE WHEN Id BETWEEN 16 AND 115 THEN 1 ELSE 0 END,"
    "CASE WHEN Id BETWEEN 16 AND 115 THEN Id ELSE PlayerXUIDHash(Id) END";

using AssignString = void* (*)(void*, const char*, size_t);
using ResolveDriver = void* (*)(void*, uint32_t, uint32_t);
using PrepareOpponents = void (*)(uint32_t);
using CinematicIdentity = uint32_t (*)(uint8_t);
using ProfileCharacter = uint8_t (*)(void*);
using RequestOpponents = void (*)(void*);
AssignString original_assign = nullptr;
ResolveDriver original_driver = nullptr;
PrepareOpponents original_prepare = nullptr;
CinematicIdentity original_cinematic_identity = nullptr;
ProfileCharacter original_profile_character = nullptr;
std::array<RequestOpponents, 2> original_race_requests{};
uint32_t* prepared_mode = nullptr;
const FH3ModApi* platform = nullptr;
FH3Mod* registered_mod = nullptr;
std::mutex opponent_lock;
std::mutex prepare_lock;
std::array<std::vector<uint32_t>, 2> candidates;
std::array<uint32_t, avatar_count> cinematic_identities{};
std::array<uint32_t, 14> slots{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
std::mt19937 random_engine;
std::atomic_uint32_t pool_revision{0};
uint32_t prepared_revision = 0;

void* assign_picker_query(void* result, const char*, size_t) {
    return original_assign(result, query, sizeof(query) - 1);
}

uint32_t opponent_slot(uint32_t id, uint32_t mode) {
    if (mode == 0 || id >= slots.size()) return id;
    std::lock_guard<std::mutex> lock(opponent_lock);
    return slots[id];
}

void* resolve_warmup_avatar(void* result, uint32_t id, uint32_t mode) {
    return original_driver(result, opponent_slot(id, mode), mode);
}

uint32_t cinematic_identity(uint8_t id) {
    if (id < first_id || id >= first_id + avatar_count) return original_cinematic_identity(id);
    static std::array<std::atomic_bool, avatar_count> seen{};
    if (!seen[id - first_id].exchange(true)) {
        char line[110];
        std::snprintf(line, sizeof(line), "Cinematic requested Encore character ID %u.", unsigned(id));
        platform->log(registered_mod, line);
    }
    return cinematic_identities[id - first_id];
}

uint8_t profile_character_for_sex(void* profile_entry) {
    const uint8_t id = original_profile_character(profile_entry);
    if (id < first_id || id >= first_id + avatar_count) return id;
    return (cinematic_identities[id - first_id] >> 16) == 2 ? 0 : 7;
}

void* resolve_selected_avatar(void* result, uint32_t id, uint32_t mode) {
    const uint32_t chosen = opponent_slot(id, mode);
    void* resolved = original_driver(result, chosen, mode);
    if (!resolved || id >= first_id + avatar_count) return resolved;
    const auto* name = static_cast<const char*>(resolved);
    size_t length = 0;
    size_t capacity = 0;
    std::memcpy(&length, name + 16, sizeof(length));
    std::memcpy(&capacity, name + 24, sizeof(capacity));
    if (capacity >= 16) std::memcpy(&name, name, sizeof(name));
    if (length < 9 || std::memcmp(name, "encore", 6) != 0) return resolved;
    static std::array<std::atomic_uint32_t, first_id + avatar_count> seen{};
    const uint32_t stamp = (chosen + 1) * 2 + (mode != 0);
    if (seen[id].exchange(stamp, std::memory_order_relaxed) != stamp) {
        char message[130];
        std::snprintf(message, sizeof(message), "Game requested Encore driver ID %u, mode %u, model %.*s.",
                      id, mode, static_cast<int>((length < 32) ? length : 32), name);
        platform->log(registered_mod, message);
    }
    return resolved;
}

void shuffle_slots() {
    std::lock_guard<std::mutex> lock(opponent_lock);
    for (size_t group = 0; group < candidates.size(); ++group) {
        const uint32_t first = static_cast<uint32_t>(group * 7);
        std::array<uint32_t, 7> stock{first, first + 1, first + 2, first + 3, first + 4, first + 5, first + 6};
        auto& eligible = candidates[group];
        std::shuffle(eligible.begin(), eligible.end(), random_engine);
        std::shuffle(stock.begin(), stock.end(), random_engine);
        const size_t count = (std::min)(eligible.size(), size_t{4});
        std::copy_n(eligible.begin(), count, stock.begin());
        std::shuffle(stock.begin(), stock.end(), random_engine);
        std::copy(stock.begin(), stock.end(), slots.begin() + first);
    }
    pool_revision.fetch_add(1, std::memory_order_release);
}

template<size_t race_type>
void request_shuffled_opponents(void* state) {
    shuffle_slots();
    char line[115];
    const uint32_t revision = pool_revision.load(std::memory_order_acquire);
    std::snprintf(line, sizeof(line), "Drew mixed stock and Encore Drivatar pool %u for an offline race.", revision);
    platform->log(registered_mod, line);
    original_race_requests[race_type](state);
}

void prepare_shuffled_opponents(uint32_t mode) {
    std::lock_guard<std::mutex> lock(prepare_lock);
    const uint32_t revision = pool_revision.load(std::memory_order_acquire);
    if (*prepared_mode == mode && prepared_revision == revision) return;
    if (*prepared_mode == mode) *prepared_mode = 0;
    const uint64_t start = GetTickCount64();
    original_prepare(mode);
    prepared_revision = revision;
    char line[115];
    std::snprintf(line, sizeof(line), "Finished FH3's Drivatar preload %u in %llu ms.", revision,
                  static_cast<unsigned long long>(GetTickCount64() - start));
    platform->log(registered_mod, line);
}

DWORD WINAPI install_order_hook(void*) {
    auto* base = static_cast<unsigned char*>(platform->wait_for_code(60000));
    if (!base || std::memcmp(base + query_call, stock_call, sizeof(stock_call)) != 0) {
        platform->log(registered_mod, "The Character Select order hook is unavailable on this build.");
        return 1;
    }
    void* original = nullptr;
    auto* hook = platform->hook_call(registered_mod, "Character Select roster order", base + query_call,
                                     reinterpret_cast<void*>(assign_picker_query), &original);
    if (!hook || !original) return 2;
    original_assign = reinterpret_cast<AssignString>(original);
    if (!platform->enable_hooks(registered_mod, hook)) return 3;
    platform->log(registered_mod, "Character Select now uses the original Encore lineup order.");
    if (std::memcmp(base + driver_call, stock_driver_call, sizeof(stock_driver_call)) != 0) {
        platform->log(registered_mod, "The selected driver hook is unavailable on this build.");
        return 4;
    }
    auto* driver_hook = platform->hook_call(registered_mod, "Encore driver model selection",
                                           base + driver_call, reinterpret_cast<void*>(resolve_selected_avatar),
                                           &original);
    if (!driver_hook || !original) return 5;
    original_driver = reinterpret_cast<ResolveDriver>(original);
    if (!platform->enable_hooks(registered_mod, driver_hook)) return 6;
    if (std::memcmp(base + cinematic_identity_call, stock_cinematic_identity_call, 5) != 0 ||
        std::memcmp(base + profile_sex_call, stock_profile_sex_call, 5) != 0) return 7;
    auto* cinema_hook = platform->hook_call(registered_mod, "Resolve the Encore cinematic identity",
        base + cinematic_identity_call, reinterpret_cast<void*>(cinematic_identity), &original);
    if (!cinema_hook || !original) return 7;
    original_cinematic_identity = reinterpret_cast<CinematicIdentity>(original);
    if (!platform->enable_hooks(registered_mod, cinema_hook)) return 7;
    auto* sex_hook = platform->hook_call(registered_mod, "Resolve the Encore cinematic body type",
        base + profile_sex_call, reinterpret_cast<void*>(profile_character_for_sex), &original);
    if (!sex_hook || !original) return 7;
    original_profile_character = reinterpret_cast<ProfileCharacter>(original);
    if (!platform->enable_hooks(registered_mod, sex_hook)) return 7;
    platform->log(registered_mod, "Encore cinematic identity hooks installed.");
    for (size_t index = 0; index < std::size(prepare_calls); ++index) {
        if (std::memcmp(base + prepare_calls[index], stock_prepare_calls[index], 5) != 0 ||
            std::memcmp(base + warmup_calls[index], stock_warmup_calls[index], 5) != 0) return 7;
    }
    auto* count_patch = platform->patch_bytes(registered_mod, "Preload the stock-sized driver pool",
        base + warmup_count, stock_warmup_count, limited_warmup_count, sizeof(limited_warmup_count));
    if (!count_patch || !platform->enable_hooks(registered_mod, count_patch)) return 8;
    prepared_mode = reinterpret_cast<uint32_t*>(base + warmup_mode);
    for (size_t index = 0; index < std::size(prepare_calls); ++index) {
        auto* pool_hook = platform->hook_call(registered_mod, "Use the selected Drivatar model for preload",
            base + warmup_calls[index], reinterpret_cast<void*>(resolve_warmup_avatar), &original);
        if (!pool_hook || !original || !platform->enable_hooks(registered_mod, pool_hook)) return 9;
        auto* shuffle_hook = platform->hook_call(registered_mod, "Shuffle the Drivatar pool for scene setup",
            base + prepare_calls[index], reinterpret_cast<void*>(prepare_shuffled_opponents), &original);
        if (!shuffle_hook || !original) return 10;
        original_prepare = reinterpret_cast<PrepareOpponents>(original);
        if (!platform->enable_hooks(registered_mod, shuffle_hook)) return 11;
    }
    const RequestOpponents requests[] = {request_shuffled_opponents<0>, request_shuffled_opponents<1>};
    for (size_t index = 0; index < std::size(race_opponent_requests); ++index) {
        auto* address = base + race_opponent_requests[index];
        if (std::memcmp(address, stock_race_requests[index], sizeof(stock_race_requests[index])) != 0) return 12;
        auto* race_hook = platform->hook_function(registered_mod, "Shuffle on the offline rival roster request",
            address, reinterpret_cast<void*>(requests[index]), &original);
        if (!race_hook || !original) return 12;
        original_race_requests[index] = reinterpret_cast<RequestOpponents>(original);
        if (!platform->enable_hooks(registered_mod, race_hook)) return 12;
    }
    platform->log(registered_mod, "Drivatar shuffle hooks installed for event loading.");
    return 0;
}

struct MediaFile {
    std::string path;
    std::string_view bytes;
};

bool valid_media_path(std::string_view path) {
    while (!path.empty()) {
        const auto slash = path.find('/');
        const auto component = path.substr(0, slash);
        if (component.empty() || component.front() == '.' ||
            component.back() == '.' || component.back() == ' ') return false;
        for (const char ch : component) {
            if (!(ch >= 'A' && ch <= 'Z') && !(ch >= 'a' && ch <= 'z') &&
                !(ch >= '0' && ch <= '9') && ch != '_' && ch != '-' && ch != '.' && ch != ' ') return false;
        }
        if (slash == std::string_view::npos) return true;
        path.remove_prefix(slash + 1);
    }
    return false;
}

class EmbeddedMedia {
public:
    ~EmbeddedMedia() {
        if (mapped_) UnmapViewOfFile(mapped_);
    }

    bool load(std::vector<MediaFile>& media) {
        HMODULE module = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&platform), &module)) return false;
        std::wstring name(32768, L'\0');
        const DWORD length = GetModuleFileNameW(module, name.data(), static_cast<DWORD>(name.size()));
        if (length == 0 || length >= name.size()) return false;
        HANDLE file = CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file, &size) || size.QuadPart < 24) {
            CloseHandle(file);
            return false;
        }
        HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        CloseHandle(file);
        if (!mapping) return false;
        mapped_ = static_cast<const char*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
        CloseHandle(mapping);
        if (!mapped_) return false;

        const auto limit = static_cast<uint64_t>(size.QuadPart) - 24;
        const char* footer = mapped_ + limit;
        uint64_t table_offset = 0;
        uint64_t count = 0;
        std::memcpy(&table_offset, footer + 8, 8);
        std::memcpy(&count, footer + 16, 8);
        if (std::memcmp(footer, "FH3ENCR1", 8) != 0 || table_offset >= limit || count > 10000) return false;
        const char* entry = mapped_ + table_offset;
        media.reserve(static_cast<size_t>(count));
        for (uint64_t item = 0; item < count; ++item) {
            if (footer - entry < 18) return false;
            uint16_t path_length = 0;
            uint64_t offset = 0;
            uint64_t bytes = 0;
            std::memcpy(&path_length, entry, 2);
            std::memcpy(&offset, entry + 2, 8);
            std::memcpy(&bytes, entry + 10, 8);
            entry += 18;
            if (!path_length || footer - entry < path_length || offset >= table_offset || !bytes ||
                bytes > table_offset - offset) return false;
            std::string path(entry, path_length);
            if (!valid_media_path(path)) return false;
            media.push_back({std::move(path), std::string_view(mapped_ + offset, static_cast<size_t>(bytes))});
            entry += path_length;
        }
        return entry == footer;
    }

private:
    const char* mapped_ = nullptr;
};

struct CachedMedia {
    fs::path target;
    HANDLE pin = INVALID_HANDLE_VALUE;
    bool present = false;
    bool tracked = false;
    bool created = false;
};

struct MediaRegistration {
    EmbeddedMedia embedded;
    std::vector<MediaFile> files;
    // Keep an installed file readable while the Platform's leftover sweep
    // and the background ownership registration run. Deny replacement and
    // deletion until the Platform has claimed it through its normal API.
    std::vector<CachedMedia> cache;

    ~MediaRegistration() { release_cache(); }

    void release_cache() {
        for (const auto& entry : cache) if (entry.pin != INVALID_HANDLE_VALUE) CloseHandle(entry.pin);
        cache.clear();
    }
};

std::string manifest_key(std::string path) {
    for (char& ch : path) {
        if (ch == '/') ch = '\\';
        else if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    }
    return path;
}

std::unordered_map<std::string, std::string> media_owners(const fs::path& manifest) {
    std::unordered_map<std::string, std::string> owners;
    std::ifstream input(manifest, std::ios::binary);
    std::string line;
    while (std::getline(input, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        const auto tab = line.find('\t');
        if (tab != std::string::npos && tab != 0)
            owners[manifest_key(line.substr(0, tab))] = line.substr(tab + 1);
    }
    return owners;
}

bool cache_matches(HANDLE file, std::string_view expected, std::vector<char>& buffer) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 ||
        static_cast<uint64_t>(size.QuadPart) != expected.size()) return false;
    for (size_t position = 0; position < expected.size();) {
        const auto length = static_cast<DWORD>((std::min)(buffer.size(), expected.size() - position));
        DWORD copied = 0;
        if (!ReadFile(file, buffer.data(), length, &copied, nullptr) || copied != length ||
            std::memcmp(buffer.data(), expected.data() + position, length) != 0) return false;
        position += copied;
    }
    return true;
}

bool write_cached_media(const fs::path& target, std::string_view bytes, bool replace) {
    auto temporary = target;
    temporary += L".encore-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
        std::to_wstring(GetTickCount64()) + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    size_t position = 0;
    while (position < bytes.size()) {
        const auto length = static_cast<DWORD>((std::min)(size_t{64 * 1024 * 1024}, bytes.size() - position));
        DWORD copied = 0;
        if (!WriteFile(file, bytes.data() + position, length, &copied, nullptr) || copied != length) break;
        position += copied;
    }
    CloseHandle(file);
    if (position == bytes.size() && MoveFileExW(temporary.c_str(), target.c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0))
        return true;
    DeleteFileW(temporary.c_str());
    return false;
}

bool prepare_cache(MediaRegistration& media, const fs::path& mount, const fs::path& manifest, size_t& written) {
    const auto owners = media_owners(manifest);
    const auto root = mount / "mediaoverride";
    std::unordered_set<std::string> unique_paths;
    std::unordered_set<std::wstring> checked_paths;
    std::unordered_set<std::wstring> prepared_directories;
    media.cache.reserve(media.files.size());
    for (const auto& file : media.files) {
        const auto key = manifest_key(file.path);
        const auto owner = owners.find(key);
        if (!unique_paths.insert(key).second ||
            (owner != owners.end() && owner->second != mod_name && owner->second != previous_mod_name)) {
            const auto message = "Avatar cache path already claimed: " + file.path;
            platform->log(registered_mod, message.c_str());
            return false;
        }
        const auto target = root / fs::u8path(file.path);
        CachedMedia entry{target};
        entry.tracked = owner != owners.end();
        for (auto path = target; checked_paths.insert(path.native()).second; path = path.parent_path()) {
            const auto attributes = GetFileAttributesW(path.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) {
                const auto error = GetLastError();
                if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return false;
            } else if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
                bool(attributes & FILE_ATTRIBUTE_DIRECTORY) != (path != target)) {
                return false;
            } else if (path == target) {
                entry.present = true;
            } else {
                prepared_directories.insert(path.native());
            }
            if (path == root) break;
        }
        media.cache.push_back(std::move(entry));
    }
    const auto open_cache = [](const fs::path& target) {
        return CreateFileW(target.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    };
    struct Validation {
        DWORD open_error = ERROR_SUCCESS;
        bool content_changed = false;
    };
    std::vector<Validation> validations(media.files.size());
    // Each entry has a distinct checked pathname. Verify independently and
    // retain only the matching handles, then repair serially as before.
    const size_t lanes = (std::min)(size_t{6}, media.files.size());
    const auto verify = [&](size_t lane) {
        std::vector<char> buffer(256 * 1024);
        for (size_t i = lane; i < media.files.size(); i += lanes) {
            auto& entry = media.cache[i];
            if (!entry.present) continue;
            const HANDLE file = open_cache(entry.target);
            if (file == INVALID_HANDLE_VALUE) {
                validations[i].open_error = GetLastError();
            } else if (cache_matches(file, media.files[i].bytes, buffer)) {
                entry.pin = file;
            } else {
                CloseHandle(file);
                validations[i].content_changed = true;
            }
        }
    };
    std::vector<std::future<void>> workers;
    for (size_t lane = 1; lane < lanes; ++lane)
        workers.push_back(std::async(std::launch::async, verify, lane));
    if (lanes) verify(0);
    for (auto& worker : workers) worker.get();

    for (size_t i = 0; i < media.files.size(); ++i) {
        const auto& file = media.files[i];
        auto& entry = media.cache[i];
        if (entry.pin != INVALID_HANDLE_VALUE) continue;
        const auto& validation = validations[i];
        if (validation.content_changed && !entry.tracked) {
            auto backup = entry.target;
            backup += L".bak";
            if (!CopyFileW(entry.target.c_str(), backup.c_str(), TRUE)) {
                const auto error = GetLastError();
                if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) return false;
            }
        }
        if (validation.open_error != ERROR_SUCCESS) {
            if (validation.open_error != ERROR_FILE_NOT_FOUND && validation.open_error != ERROR_PATH_NOT_FOUND)
                return false;
            entry.present = false;
        }
        const auto directory = entry.target.parent_path();
        if (prepared_directories.insert(directory.native()).second) fs::create_directories(directory);
        if (!write_cached_media(entry.target, file.bytes, entry.present)) return false;
        // A newly created path absent from the previous manifest cannot be
        // swept by the Platform. Pin tracked or pre-existing paths only.
        if (entry.tracked || entry.present) {
            entry.pin = open_cache(entry.target);
            if (entry.pin == INVALID_HANDLE_VALUE) return false;
        }
        entry.created = !entry.present;
        ++written;
    }
    return true;
}

bool publish_media(const FH3ModApi* api, FH3Mod* mod, MediaRegistration& media) {
    bool complete = true;
    for (size_t i = 0; i < media.files.size(); ++i) {
        const auto& file = media.files[i];
        auto& entry = media.cache[i];
        // The Platform backs up unowned overrides before comparing contents.
        // A file we just created has no earlier contents to back up.
        auto backup = entry.target;
        backup += L".bak";
        HANDLE temporary_backup = entry.created ?
            CreateFileW(backup.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr) : INVALID_HANDLE_VALUE;
        const bool adopted = api->set_file(mod, file.path.c_str(), file.bytes.data(), file.bytes.size()) != 0;
        if (adopted && entry.pin != INVALID_HANDLE_VALUE) {
            CloseHandle(entry.pin);
            entry.pin = INVALID_HANDLE_VALUE;
        }
        if (!adopted) complete = false;
        if (temporary_backup != INVALID_HANDLE_VALUE) CloseHandle(temporary_backup);
    }
    return complete;
}

// If the Platform refuses ownership of a verified file, keep it readable for
// this session and retry the standard install on the next launch.
std::unique_ptr<MediaRegistration> retained_cache;

DWORD WINAPI publish_cached_media(void* data) {
    std::unique_ptr<MediaRegistration> media(static_cast<MediaRegistration*>(data));
    if (platform->wait_for_mods) platform->wait_for_mods(INFINITE);
    const bool background = SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN) != FALSE;
    if (publish_media(platform, registered_mod, *media)) {
        platform->log(registered_mod, "Background ownership registration for the verified character assets completed.");
    } else {
        platform->log(registered_mod, "Character assets remain available from the verified cache; some ownership entries could not be refreshed.");
        retained_cache = std::move(media);
    }
    if (background) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    return 0;
}

std::vector<char> read_bytes(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return {};
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

std::string avatar_stem(int ordinal) {
    char name[16];
    std::snprintf(name, sizeof(name), "encore%03d", ordinal);
    return name;
}

bool configure_opponents(std::string_view registry) {
    for (int ordinal = 1; ordinal <= avatar_count; ++ordinal) {
        const auto stem = avatar_stem(ordinal);
        const auto row = registry.find("<Driver Name=\"" + stem + "\",");
        if (row == std::string::npos) return false;
        const auto end = registry.find("/>", row);
        if (end == std::string::npos) return false;
        const bool female = registry.find("AnimationPath=\"female\"", row) < end;
        const uint32_t id = first_id + ordinal - 1;
        candidates[female ? 0 : 1].push_back(id);
        cinematic_identities[ordinal - 1] = ((female ? 2u : 1u) << 16) | id;
    }
    random_engine.seed(static_cast<uint32_t>(GetTickCount64()) ^ GetCurrentProcessId());
    shuffle_slots();
    return true;
}

std::string character_sql() {
    std::string sql;
    for (int ordinal = 1; ordinal <= avatar_count; ++ordinal) {
        const std::string stem = avatar_stem(ordinal);
        const std::string id = std::to_string(first_id + ordinal - 1);
        std::array<std::string, 2> portraits;
        for (size_t size = 0; size < portraits.size(); ++size) {
            const char* folder = size == 0 ? "Small" : "Large";
            const std::string path = std::string(portrait_folder) + "/" + folder + "/" + stem + ".swatchbin";
            portraits[size] = "Game:\\" + std::string("Media\\") + path;
            for (char& ch : portraits[size]) {
                if (ch == '/') ch = '\\';
            }
        }
        // A conflicting character ID aborts this mod's database transaction.
        sql += "INSERT INTO PlayerCharacters (Id, HeadshotSmallPath, HeadshotLargePath) VALUES ("
            + id + ",'" + portraits[0] + "','" + portraits[1] + "');\n";
    }
    return sql;
}
}  // namespace

FH3MOD_EXPORT int fh3mod_init(const FH3ModApi* api) {
    if (!api || api->api_version < 16 || !api->game_dir || !*api->game_dir || !api->azimuth_dir) return 1;
    const FH3ModInfo info = {
        sizeof(FH3ModInfo), mod_name, "1.0.0", nullptr,
        "1.4.2", 0, "One first-open Encore lineup in FH3 Character Select.", 1
    };
    FH3Mod* mod = api->register_mod(&info);
    if (!mod) return 2;
    try {
        const fs::path mount = fs::path(api->game_dir);
        auto registration = std::make_unique<MediaRegistration>();
        std::vector<MediaFile> embedded_files;
        if (!registration->embedded.load(embedded_files) || embedded_files.empty() ||
            embedded_files.front().path != "drivers/Drivers.xml" || !configure_opponents(embedded_files.front().bytes)) {
            api->log(mod, "Run the Encore FH3 Characters local build to embed the avatar assets before installing this DLL.");
            return 3;
        }
        const auto base_registry = read_bytes(mount / "media" / "drivers" / "Drivers.xml");
        const auto snow_registry = read_bytes(mount.parent_path().parent_path() / "FH3 Expansions"
            / "BlizzardMountain" / "media" / "Drivers_Mountain" / "Drivers.xml");
        const bool snow = !snow_registry.empty() && snow_registry == base_registry;
        const bool mountain_models = std::any_of(embedded_files.begin(), embedded_files.end(), [](const MediaFile& file) {
            return file.path.compare(0, 17, "Drivers_Mountain/") == 0;
        });
        for (const MediaFile& file : embedded_files) {
            if (!snow && (file.path.compare(0, 26, "Cinematic_Assets_Mountain/") == 0 ||
                file.path.compare(0, 17, "Drivers_Mountain/") == 0)) continue;
            registration->files.push_back(file);
            if (snow && (file.path == "drivers/Drivers.xml" || (!mountain_models &&
                file.path.compare(0, 8, "drivers/") == 0 && file.path.find("/Textures/") == std::string::npos))) {
                registration->files.push_back({"Drivers_Mountain/" + file.path.substr(8), file.bytes});
            }
        }
        platform = api;
        registered_mod = mod;
        const auto manifest = fs::path(api->azimuth_dir) / "fh3-mods/platform-files.txt";
        const auto started = GetTickCount64();
        size_t written = 0;
        if (!prepare_cache(*registration, mount, manifest, written)) {
            api->log(mod, "Could not prepare the embedded character assets in the active media override.");
            return 6;
        }
        char status[180];
        std::snprintf(status, sizeof(status),
            "Avatar cache ready in %llu ms: prepared %zu files, reused %zu.",
            static_cast<unsigned long long>(GetTickCount64() - started), written, registration->files.size() - written);
        api->log(mod, status);
        HANDLE worker = CreateThread(nullptr, 0, install_order_hook, nullptr, 0, nullptr);
        if (!worker) {
            api->clear_file(mod, nullptr);
            return 7;
        }
        CloseHandle(worker);
        api->add_sql(mod, character_sql().c_str());
        HANDLE adoption = api->wait_for_mods ?
            CreateThread(nullptr, 0, publish_cached_media, registration.get(), 0, nullptr) : nullptr;
        if (adoption) {
            registration.release();
            CloseHandle(adoption);
        } else if (!publish_media(api, mod, *registration)) {
            retained_cache = std::move(registration);
            api->log(mod, "Character assets are usable; the Platform could not refresh their ownership.");
        }
        const auto message = "Registered " + std::to_string(avatar_count) + " Encore Character Select entries.";
        api->log(mod, message.c_str());
        return 0;
    } catch (const std::exception& error) {
        api->clear_file(mod, nullptr);
        api->log(mod, error.what());
        return 8;
    }
}
