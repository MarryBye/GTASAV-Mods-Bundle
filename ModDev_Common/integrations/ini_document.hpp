#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>
#include <windows.h>

// ============================================================================
// Standalone Integration Module: Universal Lossless INI Parser & Writer
//
// Features:
//  - Supports `;`, `#`, and `//` comments (both preceding blocks & inline,
//    plus continuation comment lines after inline comments)
//  - Recognizes `#group <Title>` visual sub-headers (Proper Shaders / Ragdoll)
//  - Extracts rich inline metadata from comments without hardcoding mods:
//      {label=...}, {min..max}, {0=Off|1=On|...}, {+Section.Key}, {dev}, (restart)
//      (0|1), (0|1|2), (default; min-max), (min..max), "High"/"Medium"/"Low"/"Off"
//  - Auto-detects live-reload hints (`ReloadCommand = ...`, `type 'PSRLD'`,
//    `"reloaded automatically"`, and GTASAV suite configs)
//  - Auto-transcodes CP1251/Latin-1 comments to UTF-8 for display while
//    preserving exact original file bytes, line endings, BOM, comments &
//    alignment on save (splices ONLY modified value spans!)
// ============================================================================
namespace integrations::ini_doc {

enum class ValueType : uint8_t {
    String    = 0,
    BoolInt   = 1, // 0 / 1
    BoolWord  = 2, // true / false (or yes/no)
    Int       = 3,
    Float     = 4,
    Enum      = 5, // explicit choice list (value + display label)
    ColorRgba = 6  // r, g, b, a (4 integers 0..255)
};

struct ChoiceOption {
    std::string rawValue;
    std::string label;
};

struct IniEntry {
    int         sectionIdx       = 0;
    size_t      lineIndex        = 0;     // index in rawLines
    size_t      valStart         = 0;     // byte offset in rawLines[lineIndex]
    size_t      valEnd           = 0;     // byte offset in rawLines[lineIndex]
    std::string groupName;                // optional preceding `#group ...`
    std::string key;
    std::string displayLabel;             // from {label=...} or prettified key
    std::string originalValue;            // value when loaded/last saved
    std::string value;                    // current edited value
    std::string description;              // UTF-8 cleaned comment text
    std::string dependsOn;                // from {+Section.Key} or {+Section}
    ValueType   type             = ValueType::String;
    bool        hasRange         = false;
    double      minVal           = 0.0;
    double      maxVal           = 1.0;
    double      step             = 1.0;
    int         decimals         = 2;
    bool        requiresRestart  = false;
    bool        isDev            = false;
    bool        boolUppercase    = false; // preserves True/False vs true/false
    bool        isHexInt         = false;
    std::vector<ChoiceOption> choices;

    bool IsDirty() const { return value != originalValue; }
};

struct IniSection {
    std::string      name;        // raw section name inside [...] (empty for root)
    std::string      description; // UTF-8 section header comments
    std::vector<int> entryIndices;
};

namespace detail {

inline std::string Trim(std::string s) {
    auto isWs = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && isWs(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && isWs(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

inline std::string ToLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

inline std::string ToUpperAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

inline bool IsValidUtf8(const std::string& s) {
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) { ++i; continue; }
        int len = 0;
        if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        else return false;
        if (i + len > n) return false;
        for (int k = 1; k < len; ++k) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        }
        i += static_cast<size_t>(len);
    }
    return true;
}

inline std::string EnsureUtf8ForDisplay(const std::string& raw) {
    if (raw.empty()) return {};
    bool allAscii = true;
    for (unsigned char c : raw) {
        if (c >= 0x80) { allAscii = false; break; }
    }
    if (allAscii || IsValidUtf8(raw)) return raw;

    // Detect likely CP1251 vs CP1252 (Latin-1): count bytes in Cyrillic range 0xC0..0xFF
    // Most non-UTF8 English/Portuguese GTA SA mods use Windows-1252; Russian ones use Windows-1251.
    // Check if high bytes are dense (Cyrillic words have runs of >= 3 bytes >= 0xC0) vs isolated accents.
    int maxRun = 0, curRun = 0;
    for (unsigned char c : raw) {
        if (c >= 0xC0 || c == 0xA8 || c == 0xB8) {
            ++curRun;
            if (curRun > maxRun) maxRun = curRun;
        } else {
            curRun = 0;
        }
    }
    UINT cp = (maxRun >= 3) ? 1251u : 1252u;
    int wlen = MultiByteToWideChar(cp, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    if (wlen <= 0) return raw;
    std::wstring ws(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(cp, 0, raw.data(), static_cast<int>(raw.size()), ws.data(), wlen);
    int ulen = WideCharToMultiByte(CP_UTF8, 0, ws.data(), wlen, nullptr, 0, nullptr, nullptr);
    if (ulen <= 0) return raw;
    std::string out(static_cast<size_t>(ulen), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), wlen, out.data(), ulen, nullptr, nullptr);
    return out;
}

inline bool IsDecorativeBar(const std::string& trimmed) {
    if (trimmed.empty()) return true;
    int punctCount = 0;
    int alnumCount = 0;
    for (unsigned char c : trimmed) {
        if (std::isalnum(c) || c >= 0x80) ++alnumCount;
        else if (c == '-' || c == '=' || c == '#' || c == '_' || c == ';' || c == '/' || c == '*') ++punctCount;
    }
    return alnumCount == 0 && punctCount >= 3;
}

inline bool IsPureCommentLine(const std::string& line, std::string* outBody = nullptr, size_t* outIndent = nullptr) {
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    if (outIndent) *outIndent = i;
    if (i >= line.size()) return false;
    if (line[i] == ';' || line[i] == '#') {
        if (outBody) *outBody = Trim(line.substr(i + 1));
        return true;
    }
    if (i + 1 < line.size() && line[i] == '/' && line[i + 1] == '/') {
        if (outBody) *outBody = Trim(line.substr(i + 2));
        return true;
    }
    // Decorative dashed/underscored divider lines without leading ;/# (e.g. DrivebySettings.ini)
    std::string t = Trim(line.substr(i));
    if (t.size() >= 12) {
        bool allDash = true;
        for (char c : t) {
            if (c != '-' && c != '_' && c != '=') { allDash = false; break; }
        }
        if (allDash) {
            if (outBody) outBody->clear();
            return true;
        }
    }
    return false;
}

// Finds the start index of an inline comment (`;`, `#`, or `//` not preceded by `:`)
// respecting double-quoted strings. Returns std::string::npos if none.
inline size_t FindInlineCommentStart(const std::string& line, size_t searchFrom) {
    bool inQuotes = false;
    for (size_t i = searchFrom; i < line.size(); ++i) {
        char c = line[i];
        if (c == '"') {
            inQuotes = !inQuotes;
            continue;
        }
        if (inQuotes) continue;
        if (c == ';' || c == '#') return i;
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') {
            // Avoid matching URLs like http:// or https://
            if (i > 0 && line[i - 1] == ':') continue;
            return i;
        }
    }
    return std::string::npos;
}

inline std::string StripCommentPrefix(const std::string& commentChunk) {
    std::string s = Trim(commentChunk);
    if (s.rfind("//", 0) == 0) s = s.substr(2);
    else if (!s.empty() && (s[0] == ';' || s[0] == '#')) s = s.substr(1);
    return Trim(s);
}

inline bool TryParseIntStrict(const std::string& s, long long& outVal, bool& outIsHex) {
    std::string t = Trim(s);
    if (t.empty()) return false;
    outIsHex = false;
    int base = 10;
    size_t idx = 0;
    if (t[0] == '-' || t[0] == '+') idx = 1;
    if (idx + 2 <= t.size() && t[idx] == '0' && (t[idx + 1] == 'x' || t[idx + 1] == 'X')) {
        base = 16;
        outIsHex = true;
        idx += 2;
    }
    if (idx >= t.size()) return false;
    char* end = nullptr;
    outVal = std::strtoll(t.c_str(), &end, base);
    return end == t.c_str() + t.size();
}

inline bool TryParseDoubleStrict(const std::string& s, double& outVal, int& outDecimals) {
    std::string t = Trim(s);
    if (t.empty()) return false;
    size_t dot = t.find('.');
    if (dot == std::string::npos) return false;
    char* end = nullptr;
    outVal = std::strtod(t.c_str(), &end);
    if (end != t.c_str() + t.size() || !std::isfinite(outVal)) return false;
    size_t fracLen = t.size() - dot - 1;
    outDecimals = std::clamp(static_cast<int>(fracLen), 1, 4);
    return true;
}

inline bool TryParseColorRgba(const std::string& s, uint8_t outRgba[4]) {
    std::vector<int> nums;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t comma = s.find(',', pos);
        std::string part = Trim((comma == std::string::npos) ? s.substr(pos) : s.substr(pos, comma - pos));
        long long v = 0;
        bool hex = false;
        if (!TryParseIntStrict(part, v, hex) || hex || v < 0 || v > 255) return false;
        nums.push_back(static_cast<int>(v));
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    if (nums.size() != 4) return false;
    for (int i = 0; i < 4; ++i) outRgba[i] = static_cast<uint8_t>(nums[i]);
    return true;
}

inline std::string PrettifyKeyName(const std::string& key) {
    if (key.empty()) return key;
    std::string out;
    out.reserve(key.size() + 8);
    for (size_t i = 0; i < key.size(); ++i) {
        char c = key[i];
        if (c == '_' || c == '.') {
            if (!out.empty() && out.back() != ' ') out.push_back(' ');
            continue;
        }
        if (i > 0 && std::isupper(static_cast<unsigned char>(c))) {
            char prev = key[i - 1];
            bool prevLower = std::islower(static_cast<unsigned char>(prev)) != 0;
            bool nextLower = (i + 1 < key.size() && std::islower(static_cast<unsigned char>(key[i + 1])) != 0);
            bool prevUpper = std::isupper(static_cast<unsigned char>(prev)) != 0;
            if (prevLower || (prevUpper && nextLower)) {
                if (!out.empty() && out.back() != ' ') out.push_back(' ');
            }
        }
        if (out.empty() || out.back() == ' ') {
            out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
        } else {
            out.push_back(c);
        }
    }
    return out;
}

inline bool LooksLikeBoolKeyOrContext(const std::string& sectionName, const std::string& key, const std::string& descLower) {
    std::string secLow = ToLowerAscii(sectionName);
    if (secLow == "modules" || secLow == "on/off" || secLow == "features" ||
        secLow == "unlock" || secLow == "autolimitfps" || secLow == "compatibility") {
        return true;
    }
    if (descLower.find("(0|1)") != std::string::npos ||
        descLower.find("0 (false) or 1 (true)") != std::string::npos ||
        descLower.find("1 = enable") != std::string::npos ||
        descLower.find("1=enable") != std::string::npos ||
        descLower.find("1=on") != std::string::npos ||
        descLower.find("1 = on") != std::string::npos ||
        descLower.find("0 = off, 1 = on") != std::string::npos ||
        descLower.find("0 = disabled") != std::string::npos ||
        descLower.find("1 = disable") != std::string::npos ||
        descLower.find("set this to 0") != std::string::npos ||
        descLower.find("set to 0") != std::string::npos ||
        descLower.find("enable or disable") != std::string::npos ||
        descLower.find("enables/disables") != std::string::npos ||
        descLower.find("master switch") != std::string::npos ||
        descLower.find("1 = вкл") != std::string::npos ||
        descLower.find("включить") != std::string::npos) {
        return true;
    }

    std::string k = ToLowerAscii(key);
    static const char* const kBoolPrefixes[] = {
        "enable", "disable", "show", "hide", "use", "allow", "auto",
        "restyle", "intercept", "no", "fix", "force", "skip", "keep",
        "preload", "render", "smooth", "silent", "unlock", "add",
        "restore", "dont", "is", "has", "b", "toggle", "patch",
        "respect", "track", "display", "play", "grant", "spawn",
        "batch", "forward", "dual", "alpha", "lod", "depth", "world",
        "buoyancy", "water", "sleep", "anatomical", "extremity", "protective",
        "headguard", "airresistance", "fall", "puppet", "legshot", "shotdown",
        "balance", "pedtype", "bullet", "melee", "physical", "player",
        "ragdoll", "stagger", "modern", "lying", "injured", "rolling",
        "active", "grounded", "rollover", "impact", "loose", "hide",
        "occupant", "deform", "ownpart", "wheel", "nonexploding", "subdivide",
        "move", "break", "solid", "blocked", "close", "interior", "bike",
        "tyre", "shot", "burst", "broken", "engine", "crash", "flipped",
        "gascap", "pedsover", "muscle", "open", "chassis", "body", "driver",
        "samp", "handling", "only", "slow", "avoid", "check", "test",
        "proportional", "smart", "true", "coloured", "directional", "sliding",
        "minimal", "sunsize", "bridged", "server", "for"
    };
    for (const char* p : kBoolPrefixes) {
        size_t len = std::strlen(p);
        if (k.size() >= len && k.compare(0, len, p) == 0) {
            // Avoid false positives like "EnableKey" / "Mode" / "Max..." / "Min..." / "Price" / "Cost" / "Delay" / "Speed" / "Radius" / "Scale" / "Count" / "Limit" / "Level" / "Time" / "Distance" / "Mult" / "Factor" / "Threshold" / "Strength" / "Chance" / "Health" / "Impulse" / "Duration" / "Interval" / "Offset" / "Size" / "Width" / "Height"
            static const char* const kNumericSuffixes[] = {
                "key", "mode", "max", "min", "price", "cost", "delay", "speed",
                "radius", "scale", "count", "limit", "level", "time", "ms",
                "sec", "dist", "distance", "mult", "multiplier", "factor",
                "threshold", "strength", "chance", "health", "impulse",
                "interval", "offset", "size", "width", "height", "pct",
                "percent", "rate", "volume", "angle", "deg", "hz", "mb",
                "ref", "soft", "band", "color", "theme", "ringtone", "style",
                "shape", "layout", "preset", "type", "id", "start", "end",
                "steps", "threads", "damage", "depth", "margin", "life",
                "verts", "nodes", "spacing", "give", "travel", "dent", "mass",
                "case", "units"
            };
            bool endsNumeric = false;
            for (const char* sfx : kNumericSuffixes) {
                size_t slen = std::strlen(sfx);
                if (k.size() >= slen && k.compare(k.size() - slen, slen, sfx) == 0) {
                    endsNumeric = true;
                    break;
                }
            }
            if (!endsNumeric) return true;
        }
    }
    return false;
}

inline double ComputeNiceStep(double minV, double maxV, bool isFloat, int decimals) {
    double span = std::fabs(maxV - minV);
    if (!isFloat) {
        if (span <= 30.0) return 1.0;
        if (span <= 200.0) return 5.0;
        if (span <= 1000.0) return 10.0;
        if (span <= 10000.0) return 100.0;
        return 500.0;
    }
    if (span > 0.0) {
        if (span <= 0.5)  return 0.01;
        if (span <= 2.0)  return 0.05;
        if (span <= 10.0) return 0.1;
        if (span <= 50.0) return 0.5;
        if (span <= 250.0) return 1.0;
        return 5.0;
    }
    if (decimals >= 3) return 0.01;
    if (decimals == 2) return 0.05;
    return 0.1;
}

inline std::string FormatDoubleClean(double v, int decimals) {
    char buf[64];
    int d = std::clamp(decimals, 1, 4);
    std::snprintf(buf, sizeof(buf), "%.*f", d, v);
    std::string s(buf);
    // Keep at least 1 digit after decimal point so type stays Float
    while (s.size() > 2 && s.back() == '0' && s[s.size() - 2] != '.') {
        s.pop_back();
    }
    if (s == "-0.0") s = "0.0";
    return s;
}

// Parses `{...}` metadata tags (Proper Shaders / Proper Ragdoll / GTASAV convention)
// and removes them cleanly from the description text!
inline void ParseBraceMetadataAndCleanDescription(IniEntry& e) {
    std::string src = e.description;
    std::string cleaned;
    cleaned.reserve(src.size());

    size_t i = 0;
    while (i < src.size()) {
        if (src[i] == '{') {
            size_t close = src.find('}', i + 1);
            if (close != std::string::npos) {
                std::string tag = Trim(src.substr(i + 1, close - i - 1));
                std::string tagLow = ToLowerAscii(tag);
                bool consumed = false;

                if (tagLow.rfind("label=", 0) == 0) {
                    e.displayLabel = Trim(tag.substr(6));
                    consumed = true;
                } else if (tagLow == "dev" || tagLow == "file") {
                    if (tagLow == "dev") e.isDev = true;
                    consumed = true;
                } else if (!tag.empty() && tag[0] == '+') {
                    e.dependsOn = Trim(tag.substr(1));
                    consumed = true;
                } else if (tag.find("..") != std::string::npos && tag.find('=') == std::string::npos) {
                    size_t dots = tag.find("..");
                    std::string lhs = Trim(tag.substr(0, dots));
                    std::string rhs = Trim(tag.substr(dots + 2));
                    char* e1 = nullptr;
                    char* e2 = nullptr;
                    double lo = std::strtod(lhs.c_str(), &e1);
                    double hi = std::strtod(rhs.c_str(), &e2);
                    if (e1 == lhs.c_str() + lhs.size() && e2 == rhs.c_str() + rhs.size() &&
                        std::isfinite(lo) && std::isfinite(hi) && hi > lo) {
                        e.hasRange = true;
                        e.minVal   = lo;
                        e.maxVal   = hi;
                        consumed   = true;
                    }
                } else if (tag.find('=') != std::string::npos && tag.find('|') != std::string::npos) {
                    // {0=Off|1=Errors|2=Warnings}
                    std::vector<ChoiceOption> opts;
                    size_t pos = 0;
                    while (pos <= tag.size()) {
                        size_t bar = tag.find('|', pos);
                        std::string part = Trim((bar == std::string::npos) ? tag.substr(pos) : tag.substr(pos, bar - pos));
                        size_t eq = part.find('=');
                        if (eq != std::string::npos) {
                            ChoiceOption opt;
                            opt.rawValue = Trim(part.substr(0, eq));
                            opt.label    = Trim(part.substr(eq + 1));
                            if (!opt.rawValue.empty() && !opt.label.empty()) {
                                opts.push_back(std::move(opt));
                            }
                        }
                        if (bar == std::string::npos) break;
                        pos = bar + 1;
                    }
                    if (opts.size() >= 2) {
                        e.choices = std::move(opts);
                        e.type    = ValueType::Enum;
                        consumed  = true;
                    }
                }

                if (consumed) {
                    i = close + 1;
                    continue;
                }
            }
        }
        cleaned.push_back(src[i]);
        ++i;
    }

    // Check `(restart)` marker
    std::string low = ToLowerAscii(cleaned);
    if (low.find("(restart)") != std::string::npos) {
        e.requiresRestart = true;
        // Remove `(restart)` cleanly
        size_t pos = low.find("(restart)");
        cleaned.erase(pos, 9);
    }

    // Collapse duplicate spaces created by stripped tags
    std::string finalDesc;
    finalDesc.reserve(cleaned.size());
    bool prevSpace = false;
    for (char c : cleaned) {
        if (c == ' ' || c == '\t') {
            if (!prevSpace && !finalDesc.empty() && finalDesc.back() != '\n') {
                finalDesc.push_back(' ');
            }
            prevSpace = true;
        } else {
            if (c == '\n') {
                while (!finalDesc.empty() && finalDesc.back() == ' ') finalDesc.pop_back();
            }
            finalDesc.push_back(c);
            prevSpace = false;
        }
    }
    e.description = Trim(finalDesc);
}

// Secondary heuristic metadata from common GTA SA INI comment styles (MixSets, LivelyVehiclePhysics, WidescreenFix, etc.)
inline void InferSecondaryHintsFromComment(IniEntry& e, const std::string& sectionName, const std::string& sectionDesc) {
    std::string descLow = ToLowerAscii(e.description);
    std::string secLow  = ToLowerAscii(sectionDesc);
    std::string secNameLow = ToLowerAscii(sectionName);

    // 1. Check `"High", "Medium", "Low" or "Off"` pattern (e.g., LivelyVehiclePhysics.ini [Levels])
    if (e.choices.empty()) {
        std::string valLow = ToLowerAscii(e.value);
        if ((valLow == "high" || valLow == "medium" || valLow == "low" || valLow == "off") &&
            (secNameLow == "levels" || secNameLow == "quality" ||
             descLow.find("medium") != std::string::npos || secLow.find("medium") != std::string::npos)) {
            e.type = ValueType::Enum;
            e.choices = {
                {"off",    "Off"},
                {"low",    "Low"},
                {"medium", "Medium"},
                {"high",   "High"}
            };
            return;
        }
        if ((valLow == "mph" || valLow == "kmh") &&
            (descLow.find("mph") != std::string::npos || descLow.find("kmh") != std::string::npos)) {
            e.type = ValueType::Enum;
            e.choices = {{"mph", "MPH"}, {"kmh", "KM/H"}};
            return;
        }
    }

    // 2. Check `(min..max)` or `(default; min-max)` in comments if no range yet
    if (!e.hasRange && (e.type == ValueType::Int || e.type == ValueType::Float)) {
        // Scan parentheticals for `a..b` or `a-b`
        size_t pos = 0;
        while ((pos = e.description.find('(', pos)) != std::string::npos) {
            size_t close = e.description.find(')', pos + 1);
            if (close == std::string::npos) break;
            std::string inside = e.description.substr(pos + 1, close - pos - 1);
            // Strip optional leading `default; `
            size_t semi = inside.find(';');
            if (semi != std::string::npos) inside = Trim(inside.substr(semi + 1));

            size_t sep = inside.find("..");
            size_t sepLen = 2;
            if (sep == std::string::npos) {
                // Look for `-` after index 0 (not a negative sign)
                for (size_t k = 1; k < inside.size(); ++k) {
                    if (inside[k] == '-' && std::isdigit(static_cast<unsigned char>(inside[k - 1]))) {
                        sep = k;
                        sepLen = 1;
                        break;
                    }
                }
            }
            if (sep != std::string::npos) {
                std::string lhs = Trim(inside.substr(0, sep));
                std::string rhs = Trim(inside.substr(sep + sepLen));
                // Strip trailing words after rhs number (e.g. `1.40, default 1.0`)
                size_t comma = rhs.find(',');
                if (comma != std::string::npos) rhs = Trim(rhs.substr(0, comma));
                char* e1 = nullptr;
                char* e2 = nullptr;
                double lo = std::strtod(lhs.c_str(), &e1);
                double hi = std::strtod(rhs.c_str(), &e2);
                if (e1 == lhs.c_str() + lhs.size() && e2 == rhs.c_str() + rhs.size() &&
                    std::isfinite(lo) && std::isfinite(hi) && hi > lo) {
                    e.hasRange = true;
                    e.minVal   = lo;
                    e.maxVal   = hi;
                    break;
                }
            }
            pos = close + 1;
        }
    }

    // 3. Check `(0|1|2)` short enum pattern for integer values
    if (e.choices.empty() && e.type == ValueType::Int) {
        size_t pos = e.description.find("(0|1|2");
        if (pos != std::string::npos) {
            size_t close = e.description.find(')', pos);
            if (close != std::string::npos) {
                std::string inside = e.description.substr(pos + 1, close - pos - 1);
                std::vector<ChoiceOption> opts;
                size_t cur = 0;
                bool allInt = true;
                while (cur <= inside.size()) {
                    size_t bar = inside.find('|', cur);
                    std::string tok = Trim((bar == std::string::npos) ? inside.substr(cur) : inside.substr(cur, bar - cur));
                    long long v = 0; bool hx = false;
                    if (!TryParseIntStrict(tok, v, hx) || hx) { allInt = false; break; }
                    opts.push_back({tok, tok});
                    if (bar == std::string::npos) break;
                    cur = bar + 1;
                }
                if (allInt && opts.size() >= 3) {
                    e.choices = std::move(opts);
                    e.type = ValueType::Enum;
                }
            }
        }
    }
}

inline void ClassifyEntryType(IniEntry& e, const std::string& sectionName, const std::string& sectionDesc) {
    ParseBraceMetadataAndCleanDescription(e);
    if (e.displayLabel.empty()) {
        e.displayLabel = PrettifyKeyName(e.key);
    }

    if (e.type == ValueType::Enum && !e.choices.empty()) {
        return; // Already explicitly classified by {0=A|1=B}
    }

    std::string valTrim = Trim(e.value);
    std::string valLow  = ToLowerAscii(valTrim);
    std::string descLow = ToLowerAscii(e.description);

    // 1. Word booleans (`true` / `false`)
    if (valLow == "true" || valLow == "false") {
        e.type = ValueType::BoolWord;
        e.boolUppercase = (!valTrim.empty() && std::isupper(static_cast<unsigned char>(valTrim[0])) != 0);
        return;
    }

    // 2. RGBA 4-component color (`r, g, b, a`)
    uint8_t rgba[4]{};
    if (TryParseColorRgba(valTrim, rgba)) {
        e.type = ValueType::ColorRgba;
        return;
    }

    // 3. Float (has decimal point)
    double dv = 0.0;
    int dec = 2;
    if (TryParseDoubleStrict(valTrim, dv, dec)) {
        e.type = ValueType::Float;
        e.decimals = dec;
        InferSecondaryHintsFromComment(e, sectionName, sectionDesc);
        if (e.hasRange) {
            e.step = ComputeNiceStep(e.minVal, e.maxVal, true, e.decimals);
        } else {
            double mag = std::fabs(dv);
            if (mag >= 500.0) e.step = 25.0;
            else if (mag >= 50.0) e.step = 5.0;
            else if (mag >= 10.0) e.step = 0.5;
            else if (mag >= 1.0) e.step = 0.1;
            else if (mag >= 0.1) e.step = 0.05;
            else e.step = 0.01;
        }
        return;
    }

    // 4. Integer (or 0/1 boolean)
    long long iv = 0;
    bool isHex = false;
    if (TryParseIntStrict(valTrim, iv, isHex)) {
        e.isHexInt = isHex;
        if (!isHex && !e.hasRange && (iv == 0 || iv == 1) &&
            LooksLikeBoolKeyOrContext(sectionName, e.key, descLow)) {
            e.type = ValueType::BoolInt;
            return;
        }
        // Check if range says it's float (e.g. `{0.2..15.0}` on `ActivationRadius = 60`)
        if (e.hasRange && (std::floor(e.minVal) != e.minVal || std::floor(e.maxVal) != e.maxVal) &&
            (e.maxVal - e.minVal) <= 20.0) {
            e.type = ValueType::Float;
            e.decimals = 2;
            e.step = ComputeNiceStep(e.minVal, e.maxVal, true, 2);
            return;
        }
        e.type = ValueType::Int;
        InferSecondaryHintsFromComment(e, sectionName, sectionDesc);
        if (e.type == ValueType::Int) {
            if (e.hasRange) {
                e.step = ComputeNiceStep(e.minVal, e.maxVal, false, 0);
            } else {
                long long mag = std::llabs(iv);
                if (mag >= 10000) e.step = 500.0;
                else if (mag >= 1000) e.step = 100.0;
                else if (mag >= 200) e.step = 10.0;
                else if (mag >= 50) e.step = 5.0;
                else e.step = 1.0;
            }
        }
        return;
    }

    // 5. String (check for enum choices like high/medium/low/off or mph/kmh)
    e.type = ValueType::String;
    InferSecondaryHintsFromComment(e, sectionName, sectionDesc);
}

inline std::string ExtractReloadCheatFromComment(const std::string& commentText) {
    std::string low = ToLowerAscii(commentText);
    if (low.find("reload") == std::string::npos) return {};

    // Look for `type 'CODE'`, `type "CODE"`, `typing 'CODE'`, `type CODE`
    static const char* const kTriggers[] = { "typing ", "type " };
    for (const char* trig : kTriggers) {
        size_t pos = low.find(trig);
        while (pos != std::string::npos) {
            size_t p = pos + std::strlen(trig);
            while (p < commentText.size() && (commentText[p] == ' ' || commentText[p] == '\'' || commentText[p] == '"')) ++p;
            size_t start = p;
            while (p < commentText.size() && std::isalpha(static_cast<unsigned char>(commentText[p]))) ++p;
            size_t len = p - start;
            if (len >= 4 && len <= 20) {
                std::string tok = commentText.substr(start, len);
                // Must be uppercase in source (or quoted) to avoid matching normal English words
                bool allUpper = true;
                for (char c : tok) {
                    if (!std::isupper(static_cast<unsigned char>(c))) { allUpper = false; break; }
                }
                if (allUpper) return tok;
            }
            pos = low.find(trig, pos + 1);
        }
    }
    return {};
}

} // namespace detail

struct IniDocument {
    std::string              filePath;
    std::string              fileName;
    std::string              displayName;
    std::string              headerComment;      // UTF-8 file-top description
    std::vector<std::string> rawLines;
    bool                     usesCrlf        = true;
    bool                     hasUtf8Bom      = false;
    bool                     loaded          = false;
    bool                     isDataFile      = false; // true for texture atlases / teleport lists
    bool                     isSuiteConfig   = false; // true for GTASAV.ini
    bool                     autoWatchesDisk = false; // true if mod auto-reloads INI on disk change
    std::string              reloadCheat;             // e.g. "PSRLD", "RAGDOLLRELOAD", "SETS", "MDRRELOAD"
    std::vector<IniSection>  sections;
    std::vector<IniEntry>    entries;

    bool IsDirty() const {
        for (const auto& e : entries) {
            if (e.IsDirty()) return true;
        }
        return false;
    }

    int CountDirty() const {
        int c = 0;
        for (const auto& e : entries) {
            if (e.IsDirty()) ++c;
        }
        return c;
    }

    void RevertAll() {
        for (auto& e : entries) {
            e.value = e.originalValue;
        }
    }

    // Loads and parses an INI file losslessly.
    bool Load(const std::string& path) {
        *this = IniDocument{};
        filePath = path;
        size_t sl = path.find_last_of("\\/");
        fileName = (sl != std::string::npos) ? path.substr(sl + 1) : path;
        size_t dot = fileName.find_last_of('.');
        displayName = (dot != std::string::npos) ? fileName.substr(0, dot) : fileName;

        std::ifstream f(path, std::ios::in | std::ios::binary);
        if (!f.is_open()) return false;

        std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        f.close();

        if (content.size() >= 3 &&
            static_cast<unsigned char>(content[0]) == 0xEF &&
            static_cast<unsigned char>(content[1]) == 0xBB &&
            static_cast<unsigned char>(content[2]) == 0xBF) {
            hasUtf8Bom = true;
            content.erase(0, 3);
        }

        // Detect line ending style
        usesCrlf = (content.find("\r\n") != std::string::npos);

        // Split into rawLines preserving every line exactly (without \r or \n)
        size_t pos = 0;
        while (pos <= content.size()) {
            size_t nl = content.find('\n', pos);
            std::string line = (nl == std::string::npos) ? content.substr(pos) : content.substr(pos, nl - pos);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            rawLines.push_back(std::move(line));
            if (nl == std::string::npos) break;
            pos = nl + 1;
        }
        // Drop phantom trailing empty line from final newline if file ended with \n
        if (!content.empty() && content.back() == '\n' && !rawLines.empty() && rawLines.back().empty()) {
            rawLines.pop_back();
        }

        // Check suite config identity
        std::string fnLow = detail::ToLowerAscii(fileName);
        if (fnLow == "gtasav.ini") {
            isSuiteConfig = true;
        }

        // Parse sections, groups, comments, and key-value entries
        int currentSec = -1;
        std::string currentGroup;
        std::vector<std::string> pendingComments;
        bool seenFirstSection = false;
        bool collectingSectionDesc = false;
        int  lastEntryIdx = -1;
        bool lastEntryHadInlineComment = false;
        size_t lastEntryInlineCol = 0;

        auto flushHeaderComment = [&]() {
            if (!seenFirstSection && !pendingComments.empty()) {
                for (size_t k = 0; k < pendingComments.size(); ++k) {
                    if (!headerComment.empty()) headerComment += "\n";
                    headerComment += pendingComments[k];
                }
                pendingComments.clear();
            }
        };

        for (size_t li = 0; li < rawLines.size(); ++li) {
            const std::string& line = rawLines[li];
            std::string trimmed = detail::Trim(line);

            // Blank line resets pending comments & continuation tracking
            if (trimmed.empty()) {
                flushHeaderComment();
                pendingComments.clear();
                collectingSectionDesc = false;
                lastEntryHadInlineComment = false;
                continue;
            }

            // Pure comment line?
            std::string commentBody;
            size_t commentIndent = 0;
            if (detail::IsPureCommentLine(line, &commentBody, &commentIndent)) {
                std::string bodyUtf8 = detail::EnsureUtf8ForDisplay(commentBody);
                std::string bodyLow  = detail::ToLowerAscii(bodyUtf8);

                // Check `#group <Name>` directive (Proper Shaders / Proper Ragdoll)
                if (trimmed.rfind("#group ", 0) == 0 || trimmed.rfind("#GROUP ", 0) == 0) {
                    currentGroup = detail::EnsureUtf8ForDisplay(detail::Trim(trimmed.substr(7)));
                    pendingComments.clear();
                    collectingSectionDesc = false;
                    lastEntryHadInlineComment = false;
                    continue;
                }

                // Scan for file-level hints (reload cheat / auto-watch / not-a-settings-file)
                if (reloadCheat.empty()) {
                    std::string ch = detail::ExtractReloadCheatFromComment(bodyUtf8);
                    if (!ch.empty()) reloadCheat = ch;
                }
                if (bodyLow.find("reloaded automatically") != std::string::npos ||
                    bodyLow.find("reloads automatically") != std::string::npos ||
                    bodyLow.find("toggles live") != std::string::npos) {
                    autoWatchesDisk = true;
                }
                if (!seenFirstSection && bodyLow.find("not a settings file") != std::string::npos) {
                    isDataFile = true;
                }

                if (detail::IsDecorativeBar(commentBody)) {
                    flushHeaderComment();
                    pendingComments.clear();
                    collectingSectionDesc = false;
                    lastEntryHadInlineComment = false;
                    continue;
                }

                // Continuation comment for previous inline-commented entry?
                // (e.g., ProperShaders `; Only switch it off...` or DrivebySettings indented `; 0 = ...`)
                bool isContinuation = false;
                if (lastEntryIdx >= 0 && lastEntryHadInlineComment) {
                    if (commentIndent >= 4 && lastEntryInlineCol >= 4) {
                        isContinuation = true;
                    } else {
                        // Look ahead to next non-comment non-blank line: if the next key has its OWN inline comment
                        // (or next line is blank/section/#group), this comment is a continuation of lastEntry!
                        for (size_t nj = li + 1; nj < rawLines.size(); ++nj) {
                            std::string nt = detail::Trim(rawLines[nj]);
                            if (nt.empty() || nt.front() == '[' || nt.rfind("#group ", 0) == 0) {
                                isContinuation = true;
                                break;
                            }
                            if (detail::IsPureCommentLine(rawLines[nj])) continue;
                            size_t neq = rawLines[nj].find('=');
                            if (neq != std::string::npos &&
                                detail::FindInlineCommentStart(rawLines[nj], neq + 1) != std::string::npos) {
                                isContinuation = true;
                            }
                            break;
                        }
                    }
                }

                if (isContinuation && lastEntryIdx >= 0) {
                    auto& prev = entries[static_cast<size_t>(lastEntryIdx)];
                    if (!prev.description.empty()) prev.description += "\n";
                    prev.description += bodyUtf8;
                    continue;
                }

                if (collectingSectionDesc && currentSec >= 0) {
                    auto& sec = sections[static_cast<size_t>(currentSec)];
                    // If the next non-comment line is a key WITH NO inline comment, this comment belongs to that key,
                    // UNLESS followed by a blank line or another comment before a key with inline comment!
                    bool belongsToSection = false;
                    for (size_t nj = li + 1; nj < rawLines.size(); ++nj) {
                        std::string nt = detail::Trim(rawLines[nj]);
                        if (nt.empty() || nt.front() == '[' || nt.rfind("#group ", 0) == 0) {
                            belongsToSection = true;
                            break;
                        }
                        if (detail::IsPureCommentLine(rawLines[nj])) continue;
                        size_t neq = rawLines[nj].find('=');
                        if (neq != std::string::npos &&
                            detail::FindInlineCommentStart(rawLines[nj], neq + 1) != std::string::npos) {
                            belongsToSection = true;
                        }
                        break;
                    }
                    if (belongsToSection) {
                        if (!sec.description.empty()) sec.description += "\n";
                        sec.description += bodyUtf8;
                        continue;
                    }
                    collectingSectionDesc = false;
                }

                pendingComments.push_back(std::move(bodyUtf8));
                continue;
            }

            // Section header `[Name]`?
            size_t commentPos = detail::FindInlineCommentStart(line, 0);
            std::string codePart = (commentPos != std::string::npos) ? detail::Trim(line.substr(0, commentPos)) : trimmed;
            if (codePart.size() >= 2 && codePart.front() == '[' && codePart.back() == ']') {
                flushHeaderComment();
                seenFirstSection = true;
                IniSection sec{};
                sec.name = detail::EnsureUtf8ForDisplay(detail::Trim(codePart.substr(1, codePart.size() - 2)));
                // Inline comment on section line itself (e.g. `[MAIN] ; Some general settings`)
                if (commentPos != std::string::npos) {
                    sec.description = detail::EnsureUtf8ForDisplay(detail::StripCommentPrefix(line.substr(commentPos)));
                }
                // Preceding comments right before [Section]
                if (!pendingComments.empty()) {
                    std::string pre;
                    for (const auto& pc : pendingComments) {
                        if (!pre.empty()) pre += "\n";
                        pre += pc;
                    }
                    if (!sec.description.empty()) sec.description = pre + "\n" + sec.description;
                    else sec.description = std::move(pre);
                    pendingComments.clear();
                }
                sections.push_back(std::move(sec));
                currentSec = static_cast<int>(sections.size()) - 1;
                currentGroup.clear();
                collectingSectionDesc = true;
                lastEntryIdx = -1;
                lastEntryHadInlineComment = false;
                continue;
            }

            // Key = Value line?
            size_t eq = line.find('=');
            if (eq != std::string::npos && (commentPos == std::string::npos || eq < commentPos)) {
                std::string key = detail::Trim(line.substr(0, eq));
                if (key.empty()) {
                    pendingComments.clear();
                    continue;
                }

                // Ensure at least a root section exists if file has keys before any `[Section]`
                if (currentSec < 0) {
                    flushHeaderComment();
                    seenFirstSection = true;
                    IniSection root{};
                    root.name = "General";
                    sections.push_back(std::move(root));
                    currentSec = 0;
                }

                size_t valInlineComment = detail::FindInlineCommentStart(line, eq + 1);
                size_t rawValEnd = (valInlineComment != std::string::npos) ? valInlineComment : line.size();

                // Locate exact trimmed value byte span [valStart, valEnd) inside rawLines[li]
                size_t vs = eq + 1;
                while (vs < rawValEnd && (line[vs] == ' ' || line[vs] == '\t')) ++vs;
                size_t ve = rawValEnd;
                while (ve > vs && (line[ve - 1] == ' ' || line[ve - 1] == '\t' || line[ve - 1] == '\r')) --ve;

                IniEntry e{};
                e.sectionIdx    = currentSec;
                e.lineIndex     = li;
                e.valStart      = vs;
                e.valEnd        = ve;
                e.groupName     = currentGroup;
                e.key           = key;
                e.originalValue = line.substr(vs, ve - vs);
                e.value         = e.originalValue;

                // Attach preceding comments + inline comment
                if (!pendingComments.empty()) {
                    for (const auto& pc : pendingComments) {
                        if (!e.description.empty()) e.description += "\n";
                        e.description += pc;
                    }
                    pendingComments.clear();
                }
                if (valInlineComment != std::string::npos) {
                    std::string inlineTxt = detail::EnsureUtf8ForDisplay(
                        detail::StripCommentPrefix(line.substr(valInlineComment)));
                    if (!inlineTxt.empty()) {
                        if (!e.description.empty()) e.description += "\n";
                        e.description += inlineTxt;
                    }
                    lastEntryHadInlineComment = true;
                    lastEntryInlineCol        = valInlineComment;
                } else {
                    lastEntryHadInlineComment = false;
                    lastEntryInlineCol        = 0;
                }

                // Detect `ReloadCommand = SETS` (MixSets style)
                if (detail::ToLowerAscii(key) == "reloadcommand" && !e.value.empty()) {
                    bool allAlpha = true;
                    for (char c : e.value) {
                        if (!std::isalpha(static_cast<unsigned char>(c))) { allAlpha = false; break; }
                    }
                    if (allAlpha && e.value.size() >= 3 && e.value.size() <= 20) {
                        reloadCheat = detail::ToUpperAscii(e.value);
                    }
                }

                int entryIdx = static_cast<int>(entries.size());
                entries.push_back(std::move(e));
                sections[static_cast<size_t>(currentSec)].entryIndices.push_back(entryIdx);
                lastEntryIdx = entryIdx;
                collectingSectionDesc = false;
                continue;
            }

            // Keyless line (e.g. `[RotorFixExceptions]` `maverick`, `[IgnoreMods]` `_ignore`) — preserve untouched
            pendingComments.clear();
            collectingSectionDesc = false;
            lastEntryHadInlineComment = false;
        }

        // Classify types & extract `{...}` metadata AFTER continuation comments have been attached!
        for (auto& e : entries) {
            const auto& sec = sections[static_cast<size_t>(e.sectionIdx)];
            detail::ClassifyEntryType(e, sec.name, sec.description);
        }

        // Remove empty keyless sections from UI navigation (they stay intact in rawLines!)
        // Check if file is a texture atlas data file (`[Atlas]` + `[Slices]`)
        bool hasAtlas = false, hasSlices = false;
        for (const auto& sec : sections) {
            std::string sl2 = detail::ToLowerAscii(sec.name);
            if (sl2 == "atlas")  hasAtlas  = true;
            if (sl2 == "slices") hasSlices = true;
        }
        if (hasAtlas && hasSlices) {
            isDataFile = true;
        }

        // Built-in fallback reload cheat codes for well-known mods (in case user trimmed header comments)
        if (reloadCheat.empty() && !isSuiteConfig) {
            if (fnLow.rfind("propershaders", 0) == 0)      reloadCheat = "PSRLD";
            else if (fnLow == "properragdoll.ini")         reloadCheat = "RAGDOLLRELOAD";
            else if (fnLow == "mixsets.ini")               reloadCheat = "SETS";
            else if (fnLow == "drivebysettings.ini")       reloadCheat = "MDRRELOAD";
        }
        // Known live-watching mods
        if (fnLow == "sa.leedsmoveset.ini" || fnLow == "coop.ini") {
            autoWatchesDisk = true;
        }

        loaded = true;
        return true;
    }

    // Losslessly writes modified values back to disk, preserving EVERY comment,
    // blank line, section, alignment, BOM, and line ending!
    bool Save() {
        if (!loaded || filePath.empty()) return false;

        // Splice modified entry values into rawLines and update spans
        for (auto& e : entries) {
            if (!e.IsDirty()) continue;
            if (e.lineIndex >= rawLines.size()) continue;
            std::string& line = rawLines[e.lineIndex];
            if (e.valStart <= e.valEnd && e.valEnd <= line.size()) {
                // Preserve spacing before inline comment if value length changed
                const size_t oldLen = e.valEnd - e.valStart;
                const size_t newLen = e.value.size();
                line.replace(e.valStart, oldLen, e.value);
                e.valEnd = e.valStart + newLen;
                e.originalValue = e.value;
            }
        }

        std::ofstream f(filePath, std::ios::out | std::ios::binary | std::ios::trunc);
        if (!f.is_open()) return false;
        if (hasUtf8Bom) {
            const char bom[3] = { '\xEF', '\xBB', '\xBF' };
            f.write(bom, 3);
        }
        const char* eol = usesCrlf ? "\r\n" : "\n";
        for (size_t i = 0; i < rawLines.size(); ++i) {
            f.write(rawLines[i].data(), static_cast<std::streamsize>(rawLines[i].size()));
            f.write(eol, usesCrlf ? 2 : 1);
        }
        return f.good();
    }

    // Convenience: nudge an entry left (-1) or right (+1) cleanly according to its inferred type.
    static bool AdjustEntry(IniEntry& e, int dir, bool fastStep = false) {
        if (dir == 0) return false;
        switch (e.type) {
            case ValueType::BoolInt: {
                bool cur = (std::atoi(e.value.c_str()) != 0);
                e.value = cur ? "0" : "1";
                return true;
            }
            case ValueType::BoolWord: {
                std::string low = detail::ToLowerAscii(e.value);
                bool cur = (low == "true" || low == "1" || low == "yes" || low == "on");
                bool next = !cur;
                if (e.boolUppercase) e.value = next ? "True" : "False";
                else e.value = next ? "true" : "false";
                return true;
            }
            case ValueType::Enum: {
                if (e.choices.empty()) return false;
                int curIdx = 0;
                std::string curLow = detail::ToLowerAscii(e.value);
                for (int i = 0; i < static_cast<int>(e.choices.size()); ++i) {
                    if (detail::ToLowerAscii(e.choices[static_cast<size_t>(i)].rawValue) == curLow) {
                        curIdx = i;
                        break;
                    }
                }
                int n = static_cast<int>(e.choices.size());
                int nextIdx = (curIdx + dir % n + n) % n;
                e.value = e.choices[static_cast<size_t>(nextIdx)].rawValue;
                return true;
            }
            case ValueType::Int: {
                long long cur = 0;
                bool hx = false;
                detail::TryParseIntStrict(e.value, cur, hx);
                double step = std::max(1.0, e.step) * (fastStep ? 5.0 : 1.0);
                long long next = cur + static_cast<long long>(std::llround(step * dir));
                if (e.hasRange) {
                    next = std::clamp(next,
                                      static_cast<long long>(std::llround(e.minVal)),
                                      static_cast<long long>(std::llround(e.maxVal)));
                }
                if (next == cur) return false;
                if (e.isHexInt) {
                    char buf[32];
                    std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(next));
                    e.value = buf;
                } else {
                    e.value = std::to_string(next);
                }
                return true;
            }
            case ValueType::Float: {
                double cur = std::strtod(e.value.c_str(), nullptr);
                if (!std::isfinite(cur)) cur = 0.0;
                double step = ((e.step > 0.0) ? e.step : 0.1) * (fastStep ? 5.0 : 1.0);
                double next = cur + step * dir;
                if (e.hasRange) {
                    next = std::clamp(next, e.minVal, e.maxVal);
                }
                // Snap tiny float drift near zero
                if (std::fabs(next) < 1e-6) next = 0.0;
                std::string formatted = detail::FormatDoubleClean(next, e.decimals);
                if (formatted == e.value) return false;
                e.value = std::move(formatted);
                return true;
            }
            default:
                return false;
        }
    }

    // Sets a ranged Int or Float entry from a normalized [0..1] slider fraction.
    static bool SetEntryFromSliderFrac(IniEntry& e, float frac01) {
        if (!e.hasRange) return false;
        frac01 = std::clamp(frac01, 0.0f, 1.0f);
        double v = e.minVal + static_cast<double>(frac01) * (e.maxVal - e.minVal);
        if (e.type == ValueType::Int) {
            long long iv = static_cast<long long>(std::llround(v));
            iv = std::clamp(iv,
                            static_cast<long long>(std::llround(e.minVal)),
                            static_cast<long long>(std::llround(e.maxVal)));
            std::string s = std::to_string(iv);
            if (s == e.value) return false;
            e.value = std::move(s);
            return true;
        }
        if (e.type == ValueType::Float) {
            // Quantize slightly to clean step for tidy INI files
            if (e.step > 0.0) {
                v = e.minVal + std::round((v - e.minVal) / e.step) * e.step;
                v = std::clamp(v, e.minVal, e.maxVal);
            }
            if (std::fabs(v) < 1e-6) v = 0.0;
            std::string s = detail::FormatDoubleClean(v, e.decimals);
            if (s == e.value) return false;
            e.value = std::move(s);
            return true;
        }
        return false;
    }

    static float GetEntrySliderFrac(const IniEntry& e) {
        if (!e.hasRange || e.maxVal <= e.minVal) return 0.0f;
        double v = std::strtod(e.value.c_str(), nullptr);
        if (!std::isfinite(v)) v = e.minVal;
        return std::clamp(static_cast<float>((v - e.minVal) / (e.maxVal - e.minVal)), 0.0f, 1.0f);
    }

    static std::string FormatEntryValueDisplay(const IniEntry& e, bool useRus) {
        switch (e.type) {
            case ValueType::BoolInt: {
                bool on = (std::atoi(e.value.c_str()) != 0);
                return on ? (useRus ? "ВКЛ" : "ON") : (useRus ? "ВЫКЛ" : "OFF");
            }
            case ValueType::BoolWord: {
                std::string low = detail::ToLowerAscii(e.value);
                bool on = (low == "true" || low == "1" || low == "yes" || low == "on");
                return on ? (useRus ? "ВКЛ" : "ON") : (useRus ? "ВЫКЛ" : "OFF");
            }
            case ValueType::Enum: {
                std::string low = detail::ToLowerAscii(e.value);
                for (const auto& c : e.choices) {
                    if (detail::ToLowerAscii(c.rawValue) == low) return c.label;
                }
                return e.value;
            }
            default:
                return e.value.empty() ? (useRus ? "(пусто)" : "(empty)") : e.value;
        }
    }
};

} // namespace integrations::ini_doc
