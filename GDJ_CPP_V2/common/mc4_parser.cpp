#include "mc4_parser.hpp"
#include "json.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <regex>
#include <stdexcept>

namespace gdj {

namespace {

constexpr uint8_t MC4_KEY[32] = {
    '3','0','4','c','6','5','2','8','f','6','5','9','c','7','6','6',
    '1','1','0','2','3','9','a','5','1','c','l','5','d','d','9','c'
};
constexpr uint8_t MC4_IV[16] = {
    'u','@','}','k','z','W','2','u','[','u','(','8','D','W','a','r'
};

constexpr uint8_t INV_SBOX[256] = {
    0x52,0x09,0x6A,0xD5,0x30,0x36,0xA5,0x38,0xBF,0x40,0xA3,0x9E,0x81,0xF3,0xD7,0xFB,
    0x7C,0xE3,0x39,0x82,0x9B,0x2F,0xFF,0x87,0x34,0x8E,0x43,0x44,0xC4,0xDE,0xE9,0xCB,
    0x54,0x7B,0x94,0x32,0xA6,0xC2,0x23,0x3D,0xEE,0x4C,0x95,0x0B,0x42,0xFA,0xC3,0x4E,
    0x08,0x2E,0xA1,0x66,0x28,0xD9,0x24,0xB2,0x76,0x5B,0xA2,0x49,0x6D,0x8B,0xD1,0x25,
    0x72,0xF8,0xF6,0x64,0x86,0x68,0x98,0x16,0xD4,0xA4,0x5C,0xCC,0x5D,0x65,0xB6,0x92,
    0x6C,0x70,0x48,0x50,0xFD,0xED,0xB9,0xDA,0x5E,0x15,0x46,0x57,0xA7,0x8D,0x9D,0x84,
    0x90,0xD8,0xAB,0x00,0x8C,0xBC,0xD3,0x0A,0xF7,0xE4,0x58,0x05,0xB8,0xB3,0x45,0x06,
    0xD0,0x2C,0x1E,0x8F,0xCA,0x3F,0x0F,0x02,0xC1,0xAF,0xBD,0x03,0x01,0x13,0x8A,0x6B,
    0x3A,0x91,0x11,0x41,0x4F,0x67,0xDC,0xEA,0x97,0xF2,0xCF,0xCE,0xF0,0xB4,0xE6,0x73,
    0x96,0xAC,0x74,0x22,0xE7,0xAD,0x35,0x85,0xE2,0xF9,0x37,0xE8,0x1C,0x75,0xDF,0x6E,
    0x47,0xF1,0x1A,0x71,0x1D,0x29,0xC5,0x89,0x6F,0xB7,0x62,0x0E,0xAA,0x18,0xBE,0x1B,
    0xFC,0x56,0x3E,0x4B,0xC6,0xD2,0x79,0x20,0x9A,0xDB,0xC0,0xFE,0x78,0xCD,0x5A,0xF4,
    0x1F,0xDD,0xA8,0x33,0x88,0x07,0xC7,0x31,0xB1,0x12,0x10,0x59,0x27,0x80,0xEC,0x5F,
    0x60,0x51,0x7F,0xA9,0x19,0xB5,0x4A,0x0D,0x2D,0xE5,0x7A,0x9F,0x93,0xC9,0x9C,0xEF,
    0xA0,0xE0,0x3B,0x4D,0xAE,0x2A,0xF5,0xB0,0xC8,0xEB,0xBB,0x3C,0x83,0x53,0x99,0x61,
    0x17,0x2B,0x04,0x7E,0xBA,0x77,0xD6,0x26,0xE1,0x69,0x14,0x63,0x55,0x21,0x0C,0x7D
};

struct AesTables {
    std::array<uint8_t, 256> sbox{};
    std::array<uint8_t, 256> m9{};
    std::array<uint8_t, 256> m11{};
    std::array<uint8_t, 256> m13{};
    std::array<uint8_t, 256> m14{};
    std::array<std::array<uint8_t, 16>, 15> round_keys{};

    static uint8_t xtime(uint8_t a) {
        return (a & 0x80) ? static_cast<uint8_t>((a << 1) ^ 0x1B) : static_cast<uint8_t>(a << 1);
    }
    static uint8_t gmul(uint8_t a, uint8_t b) {
        uint8_t p = 0;
        for (int i = 0; i < 8; ++i) {
            if (b & 1) p ^= a;
            a = xtime(a);
            b >>= 1;
        }
        return p;
    }

    AesTables() {
        for (int i = 0; i < 256; ++i) {
            sbox[INV_SBOX[i]] = static_cast<uint8_t>(i);
            m9[i] = gmul(static_cast<uint8_t>(i), 9);
            m11[i] = gmul(static_cast<uint8_t>(i), 11);
            m13[i] = gmul(static_cast<uint8_t>(i), 13);
            m14[i] = gmul(static_cast<uint8_t>(i), 14);
        }
        uint8_t w[240];
        std::memcpy(w, MC4_KEY, 32);
        uint8_t rcon = 1;
        size_t len = 32;
        while (len < 240) {
            uint8_t t[4] = { w[len - 4], w[len - 3], w[len - 2], w[len - 1] };
            if (len % 32 == 0) {
                uint8_t nt[4] = {
                    static_cast<uint8_t>(sbox[t[1]] ^ rcon),
                    sbox[t[2]],
                    sbox[t[3]],
                    sbox[t[0]]
                };
                std::memcpy(t, nt, 4);
                rcon = xtime(rcon);
            } else if (len % 32 == 16) {
                for (int i = 0; i < 4; ++i) t[i] = sbox[t[i]];
            }
            for (int i = 0; i < 4; ++i) {
                w[len] = w[len - 32] ^ t[i];
                ++len;
            }
        }
        for (int r = 0; r < 15; ++r) {
            std::memcpy(round_keys[r].data(), w + r * 16, 16);
        }
    }
};

const AesTables& get_aes_tables() {
    static const AesTables tables;
    return tables;
}

std::vector<uint8_t> aes256_cbc_decrypt(const std::vector<uint8_t>& ct) {
    const auto& tbl = get_aes_tables();
    std::vector<uint8_t> out(ct.size());
    std::array<uint8_t, 16> prev{};
    std::memcpy(prev.data(), MC4_IV, 16);

    for (size_t off = 0; off < ct.size(); off += 16) {
        const uint8_t* blk = ct.data() + off;
        uint8_t s[16];
        for (int i = 0; i < 16; ++i) s[i] = blk[i] ^ tbl.round_keys[14][i];

        for (int r = 13; r >= 1; --r) {
            uint8_t t[16] = {
                INV_SBOX[s[0]],  INV_SBOX[s[13]], INV_SBOX[s[10]], INV_SBOX[s[7]],
                INV_SBOX[s[4]],  INV_SBOX[s[1]],  INV_SBOX[s[14]], INV_SBOX[s[11]],
                INV_SBOX[s[8]],  INV_SBOX[s[5]],  INV_SBOX[s[2]],  INV_SBOX[s[15]],
                INV_SBOX[s[12]], INV_SBOX[s[9]],  INV_SBOX[s[6]],  INV_SBOX[s[3]]
            };
            for (int i = 0; i < 16; ++i) t[i] ^= tbl.round_keys[r][i];
            for (int c = 0; c < 16; c += 4) {
                uint8_t a0 = t[c], a1 = t[c + 1], a2 = t[c + 2], a3 = t[c + 3];
                s[c]     = tbl.m14[a0] ^ tbl.m11[a1] ^ tbl.m13[a2] ^ tbl.m9[a3];
                s[c + 1] = tbl.m9[a0]  ^ tbl.m14[a1] ^ tbl.m11[a2] ^ tbl.m13[a3];
                s[c + 2] = tbl.m13[a0] ^ tbl.m9[a1]  ^ tbl.m14[a2] ^ tbl.m11[a3];
                s[c + 3] = tbl.m11[a0] ^ tbl.m13[a1] ^ tbl.m9[a2]  ^ tbl.m14[a3];
            }
        }
        const auto& rk0 = tbl.round_keys[0];
        uint8_t f[16] = {
            static_cast<uint8_t>(INV_SBOX[s[0]]  ^ rk0[0]),
            static_cast<uint8_t>(INV_SBOX[s[13]] ^ rk0[1]),
            static_cast<uint8_t>(INV_SBOX[s[10]] ^ rk0[2]),
            static_cast<uint8_t>(INV_SBOX[s[7]]  ^ rk0[3]),
            static_cast<uint8_t>(INV_SBOX[s[4]]  ^ rk0[4]),
            static_cast<uint8_t>(INV_SBOX[s[1]]  ^ rk0[5]),
            static_cast<uint8_t>(INV_SBOX[s[14]] ^ rk0[6]),
            static_cast<uint8_t>(INV_SBOX[s[11]] ^ rk0[7]),
            static_cast<uint8_t>(INV_SBOX[s[8]]  ^ rk0[8]),
            static_cast<uint8_t>(INV_SBOX[s[5]]  ^ rk0[9]),
            static_cast<uint8_t>(INV_SBOX[s[2]]  ^ rk0[10]),
            static_cast<uint8_t>(INV_SBOX[s[15]] ^ rk0[11]),
            static_cast<uint8_t>(INV_SBOX[s[12]] ^ rk0[12]),
            static_cast<uint8_t>(INV_SBOX[s[9]]  ^ rk0[13]),
            static_cast<uint8_t>(INV_SBOX[s[6]]  ^ rk0[14]),
            static_cast<uint8_t>(INV_SBOX[s[3]]  ^ rk0[15])
        };
        for (int i = 0; i < 16; ++i) out[off + i] = f[i] ^ prev[i];
        std::memcpy(prev.data(), blk, 16);
    }

    if (!out.empty()) {
        uint8_t pad = out.back();
        if (pad >= 1 && pad <= 16 && out.size() >= pad) {
            bool valid_pad = true;
            for (size_t i = out.size() - pad; i < out.size(); ++i) {
                if (out[i] != pad) { valid_pad = false; break; }
            }
            if (valid_pad) out.resize(out.size() - pad);
        }
    }
    return out;
}

std::string trim_str(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n' || s[a] == '\0')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n' || s[b - 1] == '\0')) --b;
    return s.substr(a, b - a);
}

std::string to_upper_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string to_lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string extract_xml_attr(const std::string& tag, const std::string& attr_name) {
    std::regex re("\\b" + attr_name + "\\s*=\\s*([\"'])(.*?)\\1", std::regex::icase);
    std::smatch m;
    if (std::regex_search(tag, m, re) && m.size() >= 3) {
        return trim_str(html_unescape(m[2].str()));
    }
    return "";
}

ParsedTrainer parse_json_trainer(const std::string& text) {
    ParsedTrainer res;
    res.format = "json";
    JsonValue obj;
    if (!JsonValue::parse(text, obj) || !obj.is_object()) return res;

    res.game = trim_str(obj.get_string("name", obj.get_string("title", obj.get_string("game"))));
    const JsonValue& id_v = obj.contains("id") ? obj.get("id")
                          : obj.contains("title_id") ? obj.get("title_id")
                          : obj.contains("titleId") ? obj.get("titleId")
                          : obj.get("cusa");
    if (id_v.is_array() && !id_v.as_array().empty()) {
        res.title_id = to_upper_ascii(trim_str(id_v.as_array()[0].as_string()));
    } else {
        res.title_id = to_upper_ascii(trim_str(id_v.as_string()));
    }
    res.version = trim_str(obj.get_string("version", obj.get_string("app_ver")));

    const JsonValue& mods = obj.contains("mods") ? obj.get("mods")
                          : obj.contains("cheats") ? obj.get("cheats")
                          : obj.get("items");
    if (mods.is_array()) {
        for (const auto& m : mods.as_array()) {
            std::string t;
            if (m.is_object()) {
                t = trim_str(m.get_string("name", m.get_string("text", m.get_string("title", m.get_string("description")))));
            } else if (m.is_string()) {
                t = trim_str(m.as_string());
            }
            if (!t.empty()) res.cheat_titles.push_back(t);
        }
    }
    res.cheat_count = static_cast<int>(res.cheat_titles.size());
    return res;
}

ParsedTrainer parse_xml_trainer(const std::string& text, const std::string& fmt) {
    ParsedTrainer res;
    res.format = fmt;

    std::regex trainer_re(R"(<Trainer\b([^>]*)>)", std::regex::icase);
    std::smatch tm;
    if (std::regex_search(text, tm, trainer_re) && tm.size() >= 2) {
        std::string attrs = tm[1].str();
        res.game = extract_xml_attr(attrs, "Game");
        if (res.game.empty()) res.game = extract_xml_attr(attrs, "Name");
        res.title_id = to_upper_ascii(extract_xml_attr(attrs, "Cusa"));
        if (res.title_id.empty()) res.title_id = to_upper_ascii(extract_xml_attr(attrs, "TitleID"));
        if (res.title_id.empty()) res.title_id = to_upper_ascii(extract_xml_attr(attrs, "Id"));
        res.version = extract_xml_attr(attrs, "Version");
    }

    std::regex cheat_re(R"(<Cheat\b([^>]*)>)", std::regex::icase);
    auto begin = std::sregex_iterator(text.begin(), text.end(), cheat_re);
    auto end = std::sregex_iterator();
    for (auto it = begin; it != end; ++it) {
        std::string attrs = (*it)[1].str();
        std::string t = extract_xml_attr(attrs, "Text");
        if (t.empty()) t = extract_xml_attr(attrs, "Name");
        if (t.empty()) t = extract_xml_attr(attrs, "Description");
        if (!t.empty()) res.cheat_titles.push_back(t);
    }
    res.cheat_count = static_cast<int>(res.cheat_titles.size());
    return res;
}

} // namespace

bool has_korean(const std::string& utf8_text) {
    const unsigned char* p = reinterpret_cast<const unsigned char*>(utf8_text.data());
    size_t n = utf8_text.size();
    for (size_t i = 0; i + 2 < n; ++i) {
        if ((p[i] & 0xF0) == 0xE0 && (p[i + 1] & 0xC0) == 0x80 && (p[i + 2] & 0xC0) == 0x80) {
            uint32_t cp = ((p[i] & 0x0F) << 12) | ((p[i + 1] & 0x3F) << 6) | (p[i + 2] & 0x3F);
            if (cp >= 0xAC00 && cp <= 0xD7A3) return true;
        }
    }
    return false;
}

bool is_supported_trainer_file(const std::string& filename) {
    size_t dot = filename.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string ext = to_lower_ascii(filename.substr(dot));
    return ext == ".mc4" || ext == ".shn" || ext == ".json" || ext == ".xml";
}

std::string html_unescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            size_t semi = s.find(';', i + 1);
            if (semi != std::string::npos && semi - i <= 10) {
                std::string ent = s.substr(i + 1, semi - i - 1);
                if (ent == "amp") { out += '&'; i = semi; continue; }
                if (ent == "lt") { out += '<'; i = semi; continue; }
                if (ent == "gt") { out += '>'; i = semi; continue; }
                if (ent == "quot") { out += '"'; i = semi; continue; }
                if (ent == "apos" || ent == "#39") { out += '\''; i = semi; continue; }
                if (!ent.empty() && ent[0] == '#') {
                    try {
                        uint32_t cp = (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X'))
                            ? static_cast<uint32_t>(std::stoul(ent.substr(2), nullptr, 16))
                            : static_cast<uint32_t>(std::stoul(ent.substr(1), nullptr, 10));
                        if (cp < 0x80) out += static_cast<char>(cp);
                        else if (cp < 0x800) {
                            out += static_cast<char>(0xC0 | (cp >> 6));
                            out += static_cast<char>(0x80 | (cp & 0x3F));
                        } else if (cp < 0x10000) {
                            out += static_cast<char>(0xE0 | (cp >> 12));
                            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                            out += static_cast<char>(0x80 | (cp & 0x3F));
                        }
                        i = semi;
                        continue;
                    } catch (...) {}
                }
            }
        }
        out += s[i];
    }
    return out;
}

std::vector<uint8_t> base64_decode(const std::string& input) {
    static const int T[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };
    std::vector<uint8_t> out;
    out.reserve((input.size() * 3) / 4);
    int val = 0, valb = -8;
    for (unsigned char c : input) {
        if (c == '=') break;
        int d = T[c];
        if (d == -1) continue;
        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

std::string base64_encode(const std::vector<uint8_t>& data) {
    static constexpr char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    int val = 0, valb = -6;
    for (uint8_t c : data) {
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            out.push_back(B64[(val >> valb) & 0x3F]);
            valb -= 6;
        }
    }
    if (valb > -6) out.push_back(B64[((val << 8) >> (valb + 8)) & 0x3F]);
    while (out.size() % 4) out.push_back('=');
    return out;
}

std::string decode_trainer_to_text(const std::vector<uint8_t>& raw_bytes) {
    std::string s(raw_bytes.begin(), raw_bytes.end());
    if (s.size() >= 3 &&
        static_cast<unsigned char>(s[0]) == 0xEF &&
        static_cast<unsigned char>(s[1]) == 0xBB &&
        static_cast<unsigned char>(s[2]) == 0xBF) {
        s.erase(0, 3);
    }
    s = trim_str(s);
    if (!s.empty() && (s[0] == '<' || s[0] == '{' || s[0] == '[')) {
        return s;
    }

    std::vector<uint8_t> ct = base64_decode(s);
    if (ct.empty() || ct.size() % 16 != 0) {
        throw std::runtime_error("Invalid MC4 ciphertext block length");
    }
    std::vector<uint8_t> pt = aes256_cbc_decrypt(ct);
    std::string decoded(pt.begin(), pt.end());
    if (decoded.size() >= 3 &&
        static_cast<unsigned char>(decoded[0]) == 0xEF &&
        static_cast<unsigned char>(decoded[1]) == 0xBB &&
        static_cast<unsigned char>(decoded[2]) == 0xBF) {
        decoded.erase(0, 3);
    }
    return trim_str(decoded);
}

ParsedTrainer parse_trainer_bytes(const std::vector<uint8_t>& raw_bytes, const std::string& filename) {
    std::string ext = "mc4";
    size_t dot = filename.find_last_of('.');
    if (dot != std::string::npos && dot + 1 < filename.size()) {
        ext = to_lower_ascii(filename.substr(dot + 1));
    }
    ParsedTrainer empty;
    empty.format = ext;

    std::string text;
    try {
        text = decode_trainer_to_text(raw_bytes);
    } catch (...) {
        return empty;
    }

    if (!text.empty() && text[0] == '{') {
        try {
            return parse_json_trainer(text);
        } catch (...) {
            return empty;
        }
    }
    if (text.find('<') != std::string::npos) {
        return parse_xml_trainer(text, ext);
    }
    return empty;
}

ParsedTrainer parse_trainer_file(const std::string& filepath) {
    std::ifstream ifs(filepath, std::ios::binary);
    if (!ifs) return ParsedTrainer{};
    std::vector<uint8_t> buf((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    size_t slash = filepath.find_last_of("/\\");
    std::string fname = (slash == std::string::npos) ? filepath : filepath.substr(slash + 1);
    return parse_trainer_bytes(buf, fname);
}

} // namespace gdj
