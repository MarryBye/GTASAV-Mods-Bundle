#pragma once
#include <cstdint>
#include <string>
#include <string_view>

// ============================================================================
// Standalone Integration Module: GXT / MSKL / SanLtd / CP1251 <-> UTF-8 Codec
//
// 1. DecodeGameTextToUtf8(): Converts GTA SA .gxt / MSKL / SanLtd / CP1251
//    8-bit game strings into pure Unicode UTF-8 for Dear ImGui rendering while
//    preserving GTA formatting tags (~r~, ~g~, ~y~, ~w~, ~n~, ~k~~...~).
//    Already-valid UTF-8 strings pass through losslessly!
// 2. ToGameRussian() / ToGameAscii(): Retained solely for legacy 8-bit native
//    GTA SA CFont / CText fallback calls if GTA5UIKit ImGui host isn't loaded.
// ============================================================================
namespace integrations::mskl {

inline void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80u) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

// Strict UTF-8 validator: returns true if string contains valid multi-byte UTF-8 sequences
// (specifically checking non-ASCII sequences so 8-bit MSKL/CP1251 bytes are NOT mistaken for UTF-8).
inline bool HasValidMultiByteUtf8(std::string_view s) {
    bool sawMultibyte = false;
    size_t i = 0;
    while (i < s.size()) {
        uint8_t c0 = static_cast<uint8_t>(s[i]);
        if (c0 < 0x80u) {
            ++i;
            continue;
        }
        if ((c0 & 0xE0u) == 0xC0u) {
            if (i + 1 >= s.size()) return false;
            uint8_t c1 = static_cast<uint8_t>(s[i + 1]);
            if ((c1 & 0xC0u) != 0x80u) return false;
            uint32_t cp = ((c0 & 0x1Fu) << 6) | (c1 & 0x3Fu);
            if (cp < 0x80u) return false; // overlong
            sawMultibyte = true;
            i += 2;
        } else if ((c0 & 0xF0u) == 0xE0u) {
            if (i + 2 >= s.size()) return false;
            uint8_t c1 = static_cast<uint8_t>(s[i + 1]);
            uint8_t c2 = static_cast<uint8_t>(s[i + 2]);
            if ((c1 & 0xC0u) != 0x80u || (c2 & 0xC0u) != 0x80u) return false;
            uint32_t cp = ((c0 & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu);
            if (cp < 0x800u) return false;
            sawMultibyte = true;
            i += 3;
        } else if ((c0 & 0xF8u) == 0xF0u) {
            if (i + 3 >= s.size()) return false;
            uint8_t c1 = static_cast<uint8_t>(s[i + 1]);
            uint8_t c2 = static_cast<uint8_t>(s[i + 2]);
            uint8_t c3 = static_cast<uint8_t>(s[i + 3]);
            if ((c1 & 0xC0u) != 0x80u || (c2 & 0xC0u) != 0x80u || (c3 & 0xC0u) != 0x80u) return false;
            sawMultibyte = true;
            i += 4;
        } else {
            return false;
        }
    }
    return sawMultibyte;
}

inline uint32_t DecodeMsklHighByte(uint8_t b) {
    switch (b) {
        // Uppercase MSKL/SanLtd table (0x80..0x96, 0xA7, 0xAD)
        case 0x80: return 0x0411; // Б
        case 0x81: return 0x0424; // Ф
        case 0x82: return 0x0413; // Г
        case 0x83: return 0x0414; // Д
        case 0x84: return 0x0416; // Ж
        case 0x85: return 0x0418; // И
        case 0x86: return 0x0419; // Й
        case 0x87: return 0x041B; // Л
        case 0x88: return 0x0417; // З
        case 0x89: return 0x0426; // Ц
        case 0x8A: return 0x0429; // Щ
        case 0x8B: return 0x0412; // В
        case 0x8C: return 0x041F; // П
        case 0x8D: return 0x0427; // Ч
        case 0x8E: return 0x0428; // Ш
        case 0x8F: return 0x0422; // Т
        case 0x90: return 0x042A; // Ъ
        case 0x91: return 0x042B; // Ы
        case 0x92: return 0x042C; // Ь
        case 0x93: return 0x042D; // Э
        case 0x94: return 0x042E; // Ю
        case 0x95: return 0x042F; // Я
        case 0x96: return 0x041C; // М
        // Lowercase MSKL/SanLtd table (0x97..0xAF)
        case 0x97: return 0x0431; // б
        case 0x98: return 0x0444; // ф
        case 0x99: return 0x0433; // г
        case 0x9A: return 0x0434; // д
        case 0x9B: return 0x0436; // ж
        case 0x9C: return 0x0438; // и
        case 0x9D: return 0x0439; // й
        case 0x9E: return 0x043B; // л
        case 0x9F: return 0x0437; // з
        case 0xA0: return 0x0446; // ц
        case 0xA1: return 0x0449; // щ
        case 0xA2: return 0x0432; // в
        case 0xA3: return 0x043F; // п
        case 0xA4: return 0x0447; // ч
        case 0xA5: return 0x0448; // ш
        case 0xA6: return 0x0442; // т
        case 0xA7: return 0x044A; // ъ
        case 0xA8: return 0x044B; // ы
        case 0xA9: return 0x044C; // ь
        case 0xAA: return 0x044D; // э
        case 0xAB: return 0x044E; // ю
        case 0xAC: return 0x044F; // я
        case 0xAD: return 0x041D; // Н
        case 0xAE: return 0x043D; // н
        case 0xAF: return 0x043C; // м
        default:   return 0;
    }
}

inline uint32_t MapAsciiHomoglyphToCyrillic(char c) {
    switch (c) {
        case 'A': return 0x0410; // А
        case 'E': return 0x0415; // Е
        case 'K': return 0x041A; // К
        case 'O': return 0x041E; // О
        case 'P': return 0x0420; // Р
        case 'C': return 0x0421; // С
        case 'Y': return 0x0423; // У
        case 'X': return 0x0425; // Х
        case 'a': return 0x0430; // а
        case 'e': return 0x0435; // е
        case 'k': return 0x043A; // к
        case 'o': return 0x043E; // о
        case 'p': return 0x0440; // р
        case 'c': return 0x0441; // с
        case 'y': return 0x0443; // у
        case 'x': return 0x0445; // х
        default:  return 0;
    }
}

inline bool IsWordByte(uint8_t b) {
    if (b >= 'A' && b <= 'Z') return true;
    if (b >= 'a' && b <= 'z') return true;
    if (b == '*')             return true; // MSKL Russian uses '*' (0x2A) for 'ё' / 'Ё' (e.g. Жив*т, вс*, e*)!
    return DecodeMsklHighByte(b) != 0;
}

inline bool IsMsklUppercaseByte(uint8_t b) {
    if (b >= 'A' && b <= 'Z') return true;
    return (b >= 0x80u && b <= 0x96u) || b == 0xADu;
}

// Verified GTA SA 1.0 PC Western Font Table (0x80..0xB0) used by french.gxt, german.gxt, italian.gxt, spanish.gxt!
// Verified byte-for-byte against actual .gxt entries (RESOLUCI<8F>N=Ó, AUFL<91>SUNG=Ö, Alem<98>n=á,
// Fran<9C>ais=ç, Ingl<9E>s=é, Estad<A2>sticas=í, Configuraci<A6>n=ó, contr<A7>les=ô, Franz<A8>sisch=ö, Espa<AE>ol=ñ).
inline uint32_t DecodeGtaWesternHighByte(uint8_t b) {
    static constexpr uint16_t kWesternTable[0x31] = {
        // 0x80..0x8F
        0x00C0, 0x00C1, 0x00C2, 0x00C4, 0x00C6, 0x00C7, 0x00C8, 0x00C9, // À Á Â Ä Æ Ç È É
        0x00CA, 0x00CB, 0x00CC, 0x00CD, 0x00CE, 0x00CF, 0x00D2, 0x00D3, // Ê Ë Ì Í Î Ï Ò Ó
        // 0x90..0x9F
        0x00D4, 0x00D6, 0x00D9, 0x00DA, 0x00DB, 0x00DC, 0x00DF, 0x00E0, // Ô Ö Ù Ú Û Ü ß à
        0x00E1, 0x00E2, 0x00E4, 0x00E6, 0x00E7, 0x00E8, 0x00E9, 0x00EA, // á â ä æ ç è é ê
        // 0xA0..0xAF
        0x00EB, 0x00EC, 0x00ED, 0x00EE, 0x00EF, 0x00F2, 0x00F3, 0x00F4, // ë ì í î ï ò ó ô
        0x00F6, 0x00F9, 0x00FA, 0x00FB, 0x00FC, 0x00D1, 0x00F1, 0x00BF, // ö ù ú û ü Ñ ñ ¿
        // 0xB0
        0x00A1                                                           // ¡
    };
    if (b >= 0x80u && b <= 0xB0u) {
        return kWesternTable[b - 0x80u];
    }
    return static_cast<uint32_t>(b);
}

inline bool IsKeepAsciiAcronym(std::string_view w) {
    // Genuine uppercase English/technical abbreviations composed solely of homoglyph letters
    static constexpr const char* kKeep[] = {
        "OK", "PC", "XP", "AK", "CC", "CO", "EX", "XX", "XXX",
        "AC", "OC", "EC", "AP", "PA", "CA", "KC", "KY", "AA", "EA", "EO"
    };
    for (const char* s : kKeep) {
        if (w == s) return true;
    }
    return false;
}

inline bool IsStandalonePureHomoglyphRussianWord(std::string_view w) {
    if (w.size() < 2 || w.size() > 10) return false;
    char low[12] = {};
    for (size_t i = 0; i < w.size(); ++i) {
        char c = w[i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        low[i] = c;
    }
    std::string_view lw(low, w.size());
    static constexpr const char* kRusWords[] = {
        "kak", "kycok", "poka", "cok", "koca", "koka", "oko", "oka",
        "koc", "kac", "kacca", "kap", "kope", "kopa", "kop", "kok",
        "coka", "ceko", "ceka", "cyka", "xaka", "xak", "xox", "xop",
        "yxa", "yxo", "yko", "yca", "yc", "okoc", "okop", "pak", "pok",
        "poca", "poco", "peka", "peko", "paco", "paca", "pac", "pec",
        "cyp", "cak", "cap", "cek", "cep", "cop", "coc", "cyk", "kyp",
        "kypc", "kyc", "kyca", "kyco", "ko", "co", "ka", "pa", "po", "xa"
    };
    for (const char* s : kRusWords) {
        if (lw == s) return true;
    }
    return false;
}

// Heuristic detector: distinguishes MSKL/SanLtd Russian (0x80..0xAF + Latin homoglyphs AEKOPCYX)
// from Western European GXT (French/German/Spanish/Italian accented letters in 0x80..0xB0) even when
// the user is playing in English or another language and encounters a Russian save slot or mod text!
inline bool IsLikelyMsklRussian(std::string_view raw, bool preferRussian, bool allowWesternAccents) {
    if (preferRussian) return true;

    int  msklCount = 0;
    int  adjPairs  = 0;
    int  nonHomoglyphLatinInHighWords = 0;
    int  highWordCount = 0;
    bool prevWasMskl = false;

    size_t i = 0;
    while (i < raw.size()) {
        if (raw[i] == '~') {
            size_t end = raw.find('~', i + 1);
            if (end != std::string_view::npos && (end - i) <= 32) {
                i = end + 1;
                prevWasMskl = false;
                continue;
            }
        }
        uint8_t b = static_cast<uint8_t>(raw[i]);
        if (!IsWordByte(b)) {
            prevWasMskl = false;
            ++i;
            continue;
        }
        bool wordHasMskl = false;
        int  wordNonHomo = 0;
        prevWasMskl = false;
        while (i < raw.size() && raw[i] != '~' && IsWordByte(static_cast<uint8_t>(raw[i]))) {
            uint8_t wb = static_cast<uint8_t>(raw[i]);
            if (DecodeMsklHighByte(wb) != 0) {
                wordHasMskl = true;
                ++msklCount;
                if (prevWasMskl) ++adjPairs;
                prevWasMskl = true;
            } else {
                prevWasMskl = false;
                if (wb != '*' && MapAsciiHomoglyphToCyrillic(static_cast<char>(wb)) == 0) {
                    ++wordNonHomo;
                }
            }
            ++i;
        }
        if (wordHasMskl) {
            ++highWordCount;
            nonHomoglyphLatinInHighWords += wordNonHomo;
        }
    }

    if (msklCount <= 0) return false;
    // English (american.gxt) NEVER uses 0x80..0xAF accented bytes -> any MSKL bytes when not in FR/DE/ES/IT
    // (or whenever words with high bytes contain zero non-homoglyph Latin letters like f/g/h/i/l/n/r/s/t/u)
    // is unequivocally Russian MSKL/SanLtd text (e.g. Russian GTASAsf1..8 save names opened in English GTA SA)!
    if (!allowWesternAccents && nonHomoglyphLatinInHighWords == 0) return true;
    if (!allowWesternAccents && (adjPairs >= 1 || msklCount >= 2)) return true;
    if (nonHomoglyphLatinInHighWords == 0 && (adjPairs >= 1 || msklCount >= 2 || highWordCount >= 2)) return true;
    return false;
}

// Decodes any GTA SA .gxt / MSKL / SanLtd / CP1251 / Western GXT / UTF-8 string into pure Unicode UTF-8!
// Automatically detects mixed-language strings (e.g. Russian save slots opened while playing in English).
// Preserves GTA color/control tokens (~r~, ~g~, ~y~, ~w~, ~n~, ~k~~...~).
inline std::string DecodeGameTextToUtf8(std::string_view raw, bool preferRussian = false, bool allowWesternAccents = false) {
    if (raw.empty()) return {};

    // Scan for high bytes, MSKL '*' ('ё'), and pure-homoglyph Russian words
    bool hasHigh = false;
    bool hasStar = false;
    int msklCount = 0;
    int cp1251Count = 0;
    for (size_t i = 0; i < raw.size(); ++i) {
        uint8_t b = static_cast<uint8_t>(raw[i]);
        if (b == '*') {
            hasStar = true;
        } else if (b >= 0x80u) {
            hasHigh = true;
            if (b >= 0x80u && b <= 0xAFu) ++msklCount;
            else if (b >= 0xC0u)          ++cp1251Count;
        }
    }

    // Already valid UTF-8 (e.g. modern ui::Loc / lang/*.ini strings): return untouched!
    if (hasHigh && HasValidMultiByteUtf8(raw)) {
        return std::string(raw);
    }

    // Check if a pure-ASCII Russian GXT string contains standalone MSKL homoglyph words (e.g. "Kak", "Kycok")
    bool hasPureAsciiRusHomoglyph = false;
    if (!hasHigh && preferRussian && !hasStar) {
        size_t i = 0;
        while (i < raw.size()) {
            if (raw[i] == '~') {
                size_t end = raw.find('~', i + 1);
                if (end != std::string_view::npos && (end - i) <= 32) { i = end + 1; continue; }
            }
            if (!IsWordByte(static_cast<uint8_t>(raw[i]))) { ++i; continue; }
            size_t ws = i;
            while (i < raw.size() && raw[i] != '~' && IsWordByte(static_cast<uint8_t>(raw[i]))) ++i;
            if (IsStandalonePureHomoglyphRussianWord(raw.substr(ws, i - ws))) {
                hasPureAsciiRusHomoglyph = true;
                break;
            }
        }
    }

    if (!hasHigh && !(preferRussian && (hasStar || hasPureAsciiRusHomoglyph))) {
        return std::string(raw);
    }

    // Standard CP1251 (1C / Steam Russian / Windows-1251 save names & mods):
    // 0xC0..0xFF NEVER appear in GTA SA's Western font table (0x80..0xB0), so always decode CP1251 safely!
    if (cp1251Count >= 1 && cp1251Count >= msklCount) {
        std::string out;
        out.reserve(raw.size() * 2);
        for (size_t i = 0; i < raw.size(); ++i) {
            uint8_t b = static_cast<uint8_t>(raw[i]);
            if (b < 0x80u) {
                out.push_back(static_cast<char>(b));
            } else if (b >= 0xC0u) {
                AppendUtf8(out, 0x0410u + (b - 0xC0u)); // А..я
            } else if (b == 0xA8u) {
                AppendUtf8(out, 0x0401u); // Ё
            } else if (b == 0xB8u) {
                AppendUtf8(out, 0x0451u); // ё
            } else if (b == 0xB9u) {
                AppendUtf8(out, 0x2116u); // №
            } else if (b == 0x96u || b == 0x97u) {
                out.push_back('-');
            } else if (b == 0xABu || b == 0xBBu) {
                out.push_back('"');
            } else {
                out.push_back(' ');
            }
        }
        return out;
    }

    // Smart MSKL / SanLtd Russian decoding (works both when game is Russian AND for Russian save names/mod strings
    // opened while playing in English/other languages, while preserving genuine Spanish/French/German/Italian accents!)
    const bool treatAsMskl = (msklCount > 0 && IsLikelyMsklRussian(raw, preferRussian, allowWesternAccents)) ||
                             (preferRussian && (hasStar || hasPureAsciiRusHomoglyph));
    if (treatAsMskl) {
        std::string out;
        out.reserve(raw.size() * 2);
        size_t i = 0;
        while (i < raw.size()) {
            // Preserve ~...~ GTA tokens verbatim
            if (raw[i] == '~') {
                size_t end = raw.find('~', i + 1);
                if (end != std::string_view::npos && (end - i) <= 32) {
                    out.append(raw.substr(i, end - i + 1));
                    i = end + 1;
                    continue;
                }
            }

            uint8_t b = static_cast<uint8_t>(raw[i]);
            if (!IsWordByte(b)) {
                if (b < 0x80u) {
                    out.push_back(static_cast<char>(b));
                } else {
                    AppendUtf8(out, DecodeGtaWesternHighByte(b));
                }
                ++i;
                continue;
            }

            // Scan contiguous word span (stopping before '~')
            size_t ws = i;
            bool wordHasMskl = false;
            bool wordHasStar = false;
            bool wordAllHomoglyphOrMskl = true;
            int  nonStarLetters = 0;
            int  upperLetters   = 0;
            while (i < raw.size() && raw[i] != '~' && IsWordByte(static_cast<uint8_t>(raw[i]))) {
                uint8_t wb = static_cast<uint8_t>(raw[i]);
                if (wb == '*') {
                    wordHasStar = true;
                } else {
                    ++nonStarLetters;
                    if (IsMsklUppercaseByte(wb)) ++upperLetters;
                    if (DecodeMsklHighByte(wb) != 0) {
                        wordHasMskl = true;
                    } else if (MapAsciiHomoglyphToCyrillic(static_cast<char>(wb)) == 0) {
                        wordAllHomoglyphOrMskl = false;
                    }
                }
                ++i;
            }

            // Convert word to Cyrillic if:
            //   1. It contains any MSKL high byte (0x80..0xAF), OR
            //   2. It contains MSKL '*' ('ё'/'Ё') attached to letters (e.g. "e*" -> "её", "Жив*т" -> "Живёт"), OR
            //   3. Inside an MSKL Russian string (msklCount >= 1 || hasStar), ANY pure-homoglyph word of ANY length
            //      (e.g. "Kak" -> "Как", "Kycok" -> "Кусок", "Cok" -> "Сок", "K"/"C"/"O"/"A"/"y") except tiny English acronyms ("OK","PC","XP","AK"), OR
            //   4. Even in a pure-ASCII string when active GXT is Russian, known Russian homoglyph words ("Kak", "Kycok", "Poka", etc.)!
            const std::string_view wordView = raw.substr(ws, i - ws);
            const bool starAsYo = wordHasStar && (wordHasMskl || (nonStarLetters >= 1 && wordAllHomoglyphOrMskl));
            const bool allUpper = (nonStarLetters > 0 && upperLetters == nonStarLetters && nonStarLetters >= 2);
            const bool keepAcronym = !wordHasMskl && !wordHasStar && IsKeepAsciiAcronym(wordView);
            const bool convertWord = wordHasMskl || starAsYo ||
                (!keepAcronym && wordAllHomoglyphOrMskl && (msklCount >= 1 || hasStar)) ||
                (!keepAcronym && wordAllHomoglyphOrMskl && IsStandalonePureHomoglyphRussianWord(wordView));

            for (size_t j = ws; j < i; ++j) {
                uint8_t wb = static_cast<uint8_t>(raw[j]);
                if (wb == '*') {
                    if (starAsYo) {
                        AppendUtf8(out, allUpper ? 0x0401u : 0x0451u); // Ё or ё
                    } else {
                        out.push_back('*');
                    }
                } else if (uint32_t cyr = DecodeMsklHighByte(wb)) {
                    AppendUtf8(out, cyr);
                } else if (convertWord) {
                    if (uint32_t homo = MapAsciiHomoglyphToCyrillic(static_cast<char>(wb))) {
                        AppendUtf8(out, homo);
                    } else {
                        out.push_back(static_cast<char>(wb));
                    }
                } else {
                    out.push_back(static_cast<char>(wb));
                }
            }
        }
        return out;
    }

    // Official GTA SA Western glyph table (French, German, Spanish, Italian .gxt!)
    std::string out;
    out.reserve(raw.size() * 2);
    size_t i = 0;
    while (i < raw.size()) {
        if (raw[i] == '~') {
            size_t end = raw.find('~', i + 1);
            if (end != std::string_view::npos && (end - i) <= 32) {
                out.append(raw.substr(i, end - i + 1));
                i = end + 1;
                continue;
            }
        }
        uint8_t b = static_cast<uint8_t>(raw[i]);
        if (b < 0x80u) {
            out.push_back(static_cast<char>(b));
        } else {
            AppendUtf8(out, DecodeGtaWesternHighByte(b));
        }
        ++i;
    }
    return out;
}

inline std::string ToGameRussian(std::string_view utf8) {
    std::string out;
    out.reserve(utf8.size());

    size_t i = 0;
    while (i < utf8.size()) {
        uint8_t c0 = static_cast<uint8_t>(utf8[i]);
        if (c0 < 0x80) {
            out.push_back((c0 == '|') ? '-' : static_cast<char>(c0));
            ++i;
            continue;
        }
        if ((c0 & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            uint8_t c1 = static_cast<uint8_t>(utf8[i + 1]);
            uint32_t cp = ((c0 & 0x1Fu) << 6) | (c1 & 0x3Fu);
            i += 2;

            char mapped = '?';
            switch (cp) {
                case 0x00A0: mapped = ' '; break;
                case 0x00AB: mapped = '"'; break;
                case 0x00BB: mapped = '"'; break;
                case 0x0410: mapped = 'A';    break;
                case 0x0411: mapped = '\x80'; break;
                case 0x0412: mapped = '\x8B'; break;
                case 0x0413: mapped = '\x82'; break;
                case 0x0414: mapped = '\x83'; break;
                case 0x0415: mapped = 'E';    break;
                case 0x0401: mapped = 'E';    break;
                case 0x0416: mapped = '\x84'; break;
                case 0x0417: mapped = '\x88'; break;
                case 0x0418: mapped = '\x85'; break;
                case 0x0419: mapped = '\x86'; break;
                case 0x041A: mapped = 'K';    break;
                case 0x041B: mapped = '\x87'; break;
                case 0x041C: mapped = '\x96'; break;
                case 0x041D: mapped = '\xAD'; break;
                case 0x041E: mapped = 'O';    break;
                case 0x041F: mapped = '\x8C'; break;
                case 0x0420: mapped = 'P';    break;
                case 0x0421: mapped = 'C';    break;
                case 0x0422: mapped = '\x8F'; break;
                case 0x0423: mapped = 'Y';    break;
                case 0x0424: mapped = '\x81'; break;
                case 0x0425: mapped = 'X';    break;
                case 0x0426: mapped = '\x89'; break;
                case 0x0427: mapped = '\x8D'; break;
                case 0x0428: mapped = '\x8E'; break;
                case 0x0429: mapped = '\x8A'; break;
                case 0x042A: mapped = '\xA7'; break;
                case 0x042B: mapped = '\x91'; break;
                case 0x042C: mapped = '\x92'; break;
                case 0x042D: mapped = '\x93'; break;
                case 0x042E: mapped = '\x94'; break;
                case 0x042F: mapped = '\x95'; break;
                case 0x0430: mapped = 'a';    break;
                case 0x0431: mapped = '\x97'; break;
                case 0x0432: mapped = '\xA2'; break;
                case 0x0433: mapped = '\x99'; break;
                case 0x0434: mapped = '\x9A'; break;
                case 0x0435: mapped = 'e';    break;
                case 0x0451: mapped = 'e';    break;
                case 0x0436: mapped = '\x9B'; break;
                case 0x0437: mapped = '\x9F'; break;
                case 0x0438: mapped = '\x9C'; break;
                case 0x0439: mapped = '\x9D'; break;
                case 0x043A: mapped = 'k';    break;
                case 0x043B: mapped = '\x9E'; break;
                case 0x043C: mapped = '\xAF'; break;
                case 0x043D: mapped = '\xAE'; break;
                case 0x043E: mapped = 'o';    break;
                case 0x043F: mapped = '\xA3'; break;
                case 0x0440: mapped = 'p';    break;
                case 0x0441: mapped = 'c';    break;
                case 0x0442: mapped = '\xA6'; break;
                case 0x0443: mapped = 'y';    break;
                case 0x0444: mapped = '\x98'; break;
                case 0x0445: mapped = 'x';    break;
                case 0x0446: mapped = '\xA0'; break;
                case 0x0447: mapped = '\xA4'; break;
                case 0x0448: mapped = '\xA5'; break;
                case 0x0449: mapped = '\xA1'; break;
                case 0x044A: mapped = '\xA7'; break;
                case 0x044B: mapped = '\xA8'; break;
                case 0x044C: mapped = '\xA9'; break;
                case 0x044D: mapped = '\xAA'; break;
                case 0x044E: mapped = '\xAB'; break;
                case 0x044F: mapped = '\xAC'; break;
                default: mapped = ' '; break;
            }
            out.push_back(mapped);
            continue;
        }
        if ((c0 & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            uint8_t c1 = static_cast<uint8_t>(utf8[i + 1]);
            uint8_t c2 = static_cast<uint8_t>(utf8[i + 2]);
            uint32_t cp = ((c0 & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu);
            i += 3;
            switch (cp) {
                case 0x2013:
                case 0x2014:
                case 0x2212: out.push_back('-'); break;
                case 0x2018:
                case 0x2019: out.push_back('\''); break;
                case 0x201C:
                case 0x201D: out.push_back('"'); break;
                case 0x2026: out.append("..."); break;
                case 0x2116: out.push_back('#'); break;
                default: out.push_back(' '); break;
            }
            continue;
        }
        if ((c0 & 0xF8) == 0xF0) i += 4;
        else ++i;
        out.push_back(' ');
    }
    return out;
}

inline std::string ToGameAscii(std::string_view utf8) {
    std::string out;
    out.reserve(utf8.size());
    size_t i = 0;
    while (i < utf8.size()) {
        uint8_t c0 = static_cast<uint8_t>(utf8[i]);
        if (c0 < 0x80) {
            out.push_back((c0 == '|') ? '-' : static_cast<char>(c0));
            ++i;
            continue;
        }
        if ((c0 & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            uint8_t c1 = static_cast<uint8_t>(utf8[i + 1]);
            uint8_t c2 = static_cast<uint8_t>(utf8[i + 2]);
            uint32_t cp = ((c0 & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu);
            i += 3;
            if (cp == 0x2013 || cp == 0x2014 || cp == 0x2212) out.push_back('-');
            else if (cp == 0x2026) out.append("...");
            else out.push_back(' ');
            continue;
        }
        if ((c0 & 0xE0) == 0xC0) i += 2;
        else if ((c0 & 0xF8) == 0xF0) i += 4;
        else ++i;
        out.push_back(' ');
    }
    return out;
}

} // namespace integrations::mskl

namespace text {
inline std::string DecodeToUtf8(std::string_view raw, bool preferRussian = true) {
    return integrations::mskl::DecodeGameTextToUtf8(raw, preferRussian);
}
inline std::string ToGameRussian(std::string_view utf8) {
    return integrations::mskl::ToGameRussian(utf8);
}
inline std::string ToGameAscii(std::string_view utf8) {
    return integrations::mskl::ToGameAscii(utf8);
}
} // namespace text
