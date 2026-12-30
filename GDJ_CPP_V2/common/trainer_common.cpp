#include "trainer_common.hpp"
#include "platform_net.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace gdj {

std::string trim_copy(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

std::string to_upper_copy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string to_lower_copy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string url_encode(const std::string& s) {
    static constexpr char HEX[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += HEX[(c >> 4) & 0xF];
            out += HEX[c & 0xF];
        }
    }
    return out;
}

std::string url_encode_path(const std::string& path) {
    static constexpr char HEX[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(path.size() * 2);
    for (unsigned char c : path) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~' || c == '/') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += HEX[(c >> 4) & 0xF];
            out += HEX[c & 0xF];
        }
    }
    return out;
}

std::string get_remote_dir_for_file(const std::string& filename) {
    size_t dot = filename.find_last_of('.');
    if (dot != std::string::npos && dot + 1 < filename.size()) {
        std::string ext = to_lower_copy(filename.substr(dot + 1));
        if (ext == "mc4" || ext == "shn" || ext == "json") return ext;
    }
    return MC4_DIR;
}

std::string get_remote_path_for_item(const std::string& filename, const std::string& remote_path) {
    if (!remote_path.empty()) return remote_path;
    return get_remote_dir_for_file(filename) + "/" + filename;
}

namespace {
inline uint32_t rol32(uint32_t v, int bits) {
    return (v << bits) | (v >> (32 - bits));
}
} // namespace

std::string sha1_hex(const uint8_t* data, size_t len) {
    uint32_t h0 = 0x67452301, h1 = 0xEFCDAB89, h2 = 0x98BADCFE, h3 = 0x10325476, h4 = 0xC3D2E1F0;
    std::vector<uint8_t> msg(data, data + len);
    msg.push_back(0x80);
    while (msg.size() % 64 != 56) msg.push_back(0);
    uint64_t bit_len = static_cast<uint64_t>(len) * 8ULL;
    for (int i = 7; i >= 0; --i) msg.push_back(static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFF));

    for (size_t off = 0; off < msg.size(); off += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(msg[off + i * 4]) << 24) |
                   (static_cast<uint32_t>(msg[off + i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(msg[off + i * 4 + 2]) << 8) |
                   static_cast<uint32_t>(msg[off + i * 4 + 3]);
        }
        for (int i = 16; i < 80; ++i) {
            w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }
        uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;
        for (int i = 0; i < 80; ++i) {
            uint32_t f = 0, k = 0;
            if (i < 20)      { f = (b & c) | ((~b) & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d;            k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else             { f = b ^ c ^ d;            k = 0xCA62C1D6; }
            uint32_t tmp = rol32(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol32(b, 30); b = a; a = tmp;
        }
        h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    }

    char buf[41];
    std::snprintf(buf, sizeof(buf), "%08x%08x%08x%08x%08x", h0, h1, h2, h3, h4);
    return buf;
}

std::string git_blob_sha1(const std::vector<uint8_t>& data) {
    std::string hdr = "blob " + std::to_string(data.size());
    std::vector<uint8_t> combined(hdr.begin(), hdr.end());
    combined.push_back(0);
    combined.insert(combined.end(), data.begin(), data.end());
    return sha1_hex(combined.data(), combined.size());
}

int64_t now_epoch_sec() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

int64_t now_epoch_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string format_iso_utc_now() {
    std::time_t t = std::time(nullptr);
    std::tm tm_utc{};
#ifdef _WIN32
    gmtime_s(&tm_utc, &t);
#else
    gmtime_r(&t, &tm_utc);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
        tm_utc.tm_year + 1900, tm_utc.tm_mon + 1, tm_utc.tm_mday,
        tm_utc.tm_hour, tm_utc.tm_min, tm_utc.tm_sec);
    return buf;
}

std::string format_local_hms_now() {
    std::time_t t = std::time(nullptr);
    std::tm tm_loc{};
#ifdef _WIN32
    localtime_s(&tm_loc, &t);
#else
    localtime_r(&t, &tm_loc);
#endif
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", tm_loc.tm_hour, tm_loc.tm_min, tm_loc.tm_sec);
    return buf;
}

bool parse_iso_utc(const std::string& ts_str, double& out_epoch_sec) {
    if (ts_str.size() < 19) return false;
    int y = 0, m = 0, d = 0, hh = 0, mm = 0, ss = 0;
    if (std::sscanf(ts_str.c_str(), "%d-%d-%dT%d:%d:%d", &y, &m, &d, &hh, &mm, &ss) != 6) {
        return false;
    }
    // Howard Hinnant civil-from-days 역산 (타임존 독립적 UTC 에포크 계산)
    int64_t yr = y - (m <= 2);
    int64_t era = (yr >= 0 ? yr : yr - 399) / 400;
    int64_t yoe = yr - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = era * 146097 + doe - 719468;
    out_epoch_sec = static_cast<double>(days * 86400LL + hh * 3600LL + mm * 60LL + ss);
    return true;
}

std::vector<int> parse_version_tuple(const std::string& ver_str) {
    std::vector<int> out;
    std::string cur;
    for (unsigned char c : ver_str) {
        if (std::isdigit(c)) {
            cur += static_cast<char>(c);
        } else if (!cur.empty()) {
            try { out.push_back(std::stoi(cur)); } catch (...) {}
            cur.clear();
        }
    }
    if (!cur.empty()) {
        try { out.push_back(std::stoi(cur)); } catch (...) {}
    }
    if (out.empty()) out.push_back(0);
    return out;
}

int compare_version_tuples(const std::vector<int>& a, const std::vector<int>& b) {
    size_t n = std::max(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        int va = (i < a.size()) ? a[i] : 0;
        int vb = (i < b.size()) ? b[i] : 0;
        if (va < vb) return -1;
        if (va > vb) return 1;
    }
    return 0;
}

bool match_trainer_filename(const std::string& filename, std::string& title_id_out, std::string& version_out, std::string& ext_out) {
    static const std::regex re(R"(^([A-Z]{4}\d{5})_([0-9.]+)\.(mc4|shn|json|xml)$)", std::regex::icase);
    std::smatch m;
    if (!std::regex_match(filename, m, re) || m.size() < 4) return false;
    title_id_out = to_upper_copy(m[1].str());
    version_out = m[2].str();
    ext_out = "." + to_lower_copy(m[3].str());
    return true;
}

bool is_valid_title_id(const std::string& tid) {
    static const std::regex re(R"(^[A-Z]{4}\d{5}$)", std::regex::icase);
    return std::regex_match(trim_copy(tid), re);
}

std::vector<std::string> validate_trainer_entry(const std::string& title_id, const std::string& game_en, const std::string& game_ko, const std::string& cheats) {
    std::vector<std::string> reasons;
    if (!is_valid_title_id(title_id)) reasons.push_back("품번(Title ID) 없음");
    std::string en = trim_copy(game_en);
    std::string ko = trim_copy(game_ko);
    if ((en.empty() || en == "-") && (ko.empty() || ko == "-")) reasons.push_back("게임 제목 없음");
    std::string ch = trim_copy(cheats);
    int cnt = 0;
    if (!ch.empty() && std::all_of(ch.begin(), ch.end(), [](unsigned char c) { return std::isdigit(c); })) {
        try { cnt = std::stoi(ch); } catch (...) { cnt = 0; }
    }
    if (cnt <= 0) reasons.push_back("트레이너 항목 없음");
    return reasons;
}

std::vector<uint8_t> fetch_url_bytes(const std::string& url, int timeout_sec, const std::string& ua) {
    HttpRequest req;
    req.method = "GET";
    req.url = url;
    req.timeout_sec = timeout_sec;
    req.headers["User-Agent"] = ua;
    req.headers["Accept"] = "*/*";
    std::string rbase = raw_base_url();
    if (url.rfind(rbase, 0) == 0) {
        char sep = (url.find('?') == std::string::npos) ? '?' : '&';
        req.url += sep + std::string("t=") + std::to_string(now_epoch_ms());
        req.headers["Cache-Control"] = "no-cache";
        req.headers["Pragma"] = "no-cache";
    }
    HttpResponse resp = http_request(req);
    if (!resp.error.empty()) {
        throw std::runtime_error(resp.error);
    }
    if (resp.status_code < 200 || resp.status_code >= 300) {
        throw std::runtime_error("HTTP " + std::to_string(resp.status_code));
    }
    return resp.body;
}

JsonValue github_api_request(const std::string& method, const std::string& api_path, const std::string& token, const JsonValue* payload, int* status_out) {
    HttpRequest req;
    req.method = method;
    req.url = "https://api.github.com" + api_path;
    req.timeout_sec = 25;
    req.headers["Accept"] = "application/vnd.github+json";
    req.headers["X-GitHub-Api-Version"] = "2022-11-28";
    req.headers["User-Agent"] = "GDJ-PS5-Trainer-CPP/2.0";
    if (!token.empty()) req.headers["Authorization"] = "Bearer " + token;
    if (payload != nullptr) {
        std::string json_str = payload->dump(-1);
        req.body.assign(json_str.begin(), json_str.end());
        req.headers["Content-Type"] = "application/json; charset=utf-8";
    }
    HttpResponse resp = http_request(req);
    if (status_out) *status_out = resp.status_code;
    if (!resp.error.empty()) {
        throw std::runtime_error("네트워크 오류: " + resp.error);
    }
    std::string body_str(resp.body.begin(), resp.body.end());
    if (resp.status_code < 200 || resp.status_code >= 300) {
        std::string msg = body_str;
        JsonValue err_j;
        if (JsonValue::parse(body_str, err_j) && err_j.is_object() && err_j.contains("message")) {
            msg = err_j.get_string("message");
        }
        throw std::runtime_error("HTTP " + std::to_string(resp.status_code) + ": " + msg);
    }
    if (body_str.empty()) return JsonValue::object();
    JsonValue out;
    JsonValue::parse(body_str, out);
    return out;
}

namespace {
std::vector<std::string> split_lines_keep_empty(const std::string& text) {
    std::vector<std::string> lines;
    std::string cur;
    for (char c : text) {
        if (c == '\r') continue;
        if (c == '\n') {
            lines.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

std::vector<std::string> split_pipe_cells(const std::string& line) {
    std::string s = trim_copy(line);
    if (!s.empty() && s.front() == '|') s.erase(0, 1);
    if (!s.empty() && s.back() == '|') s.pop_back();
    std::vector<std::string> cells;
    size_t start = 0;
    while (true) {
        size_t pos = s.find('|', start);
        if (pos == std::string::npos) {
            cells.push_back(trim_copy(s.substr(start)));
            break;
        }
        cells.push_back(trim_copy(s.substr(start, pos - start)));
        start = pos + 1;
    }
    return cells;
}

std::string build_readme_summary_replaced(std::string text, size_t total_files, size_t total_cheats) {
    {
        static const std::regex en_re(R"(\d+\s+trainer files\s*·\s*\d+\s+cheats)");
        text = std::regex_replace(text, en_re, std::to_string(total_files) + " trainer files · " + std::to_string(total_cheats) + " cheats");
    }
    {
        static const std::regex ko_re(R"(트레이너 파일\s*\d+개\s*·\s*항목\s*\d+개)");
        text = std::regex_replace(text, ko_re, "트레이너 파일 " + std::to_string(total_files) + "개 · 항목 " + std::to_string(total_cheats) + "개");
    }
    return text;
}
} // namespace

ParsedReadmeTable parse_readme_table(const std::string& readme_text) {
    ParsedReadmeTable res;
    auto lines = split_lines_keep_empty(readme_text);
    int header_idx = -1;
    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
        if (lines[i].find('|') != std::string::npos &&
            lines[i].find("Title ID") != std::string::npos &&
            lines[i].find("File") != std::string::npos) {
            header_idx = i;
            break;
        }
    }
    if (header_idx == -1 || header_idx + 1 >= static_cast<int>(lines.size())) return res;
    res.data_start = header_idx + 2;
    int idx = res.data_start;
    static const std::regex link_re(R"(\[([^\]]+)\]\(([^)]+)\))");
    while (idx < static_cast<int>(lines.size())) {
        std::string s = trim_copy(lines[idx]);
        if (s.empty() || s[0] != '|') break;
        auto parts = split_pipe_cells(s);
        if (parts.size() >= 6) {
            ReadmeRow r;
            r.game_en = parts[0];
            r.game_ko = parts[1];
            r.title_id = parts[2];
            r.version = parts[3];
            r.cheats = parts[4];
            std::smatch m;
            if (std::regex_search(parts[5], m, link_re) && m.size() >= 3) {
                r.filename = trim_copy(m[1].str());
                r.remote_path = trim_copy(m[2].str());
            } else {
                r.filename = trim_copy(parts[5]);
                r.remote_path = get_remote_dir_for_file(r.filename) + "/" + r.filename;
            }
            res.rows.push_back(std::move(r));
        }
        ++idx;
    }
    res.data_end = idx;
    return res;
}

bool update_readme_content(const std::string& readme_text, const std::vector<ReadmeRow>& new_entries, std::string& updated_out, std::vector<ReadmeRow>& merged_out) {
    ParsedReadmeTable tbl = parse_readme_table(readme_text);
    if (tbl.data_start < 0) {
        updated_out = readme_text;
        return false;
    }
    std::map<std::string, ReadmeRow> by_file;
    for (const auto& r : tbl.rows) {
        by_file[to_lower_copy(r.filename)] = r;
    }
    for (const auto& entry : new_entries) {
        std::string key = to_lower_copy(entry.filename);
        ReadmeRow existing = by_file.count(key) ? by_file[key] : ReadmeRow{};
        ReadmeRow merged;
        merged.game_en = !entry.game_en.empty() ? entry.game_en : (!existing.game_en.empty() ? existing.game_en : "-");
        merged.game_ko = !entry.game_ko.empty() ? entry.game_ko : (!existing.game_ko.empty() ? existing.game_ko : "-");
        merged.title_id = entry.title_id;
        merged.version = entry.version;
        merged.cheats = !trim_copy(entry.cheats).empty() ? entry.cheats : (!existing.cheats.empty() ? existing.cheats : "-");
        merged.filename = entry.filename;
        by_file[key] = std::move(merged);
    }

    merged_out.clear();
    for (auto& [k, v] : by_file) merged_out.push_back(v);
    std::sort(merged_out.begin(), merged_out.end(), [](const ReadmeRow& a, const ReadmeRow& b) {
        std::string ta = to_upper_copy(a.title_id), tb = to_upper_copy(b.title_id);
        if (ta != tb) return ta < tb;
        if (a.version != b.version) return a.version < b.version;
        return to_lower_copy(a.filename) < to_lower_copy(b.filename);
    });

    std::vector<std::string> new_table_lines;
    size_t total_cheats = 0;
    for (const auto& r : merged_out) {
        if (!r.cheats.empty() && std::all_of(r.cheats.begin(), r.cheats.end(), [](unsigned char c) { return std::isdigit(c); })) {
            try { total_cheats += static_cast<size_t>(std::stoul(r.cheats)); } catch (...) {}
        }
        std::string sub = get_remote_dir_for_file(r.filename);
        std::string link = "[" + r.filename + "](" + sub + "/" + r.filename + ")";
        new_table_lines.push_back("| " + r.game_en + " | " + r.game_ko + " | " + r.title_id + " | " + r.version + " | " + r.cheats + " | " + link + " |");
    }

    auto lines = split_lines_keep_empty(readme_text);
    std::ostringstream oss;
    for (int i = 0; i < tbl.data_start; ++i) oss << lines[i] << "\n";
    for (const auto& tl : new_table_lines) oss << tl << "\n";
    for (int i = tbl.data_end; i < static_cast<int>(lines.size()); ++i) {
        oss << lines[i];
        if (i + 1 < static_cast<int>(lines.size()) || (!readme_text.empty() && readme_text.back() == '\n')) oss << "\n";
    }
    updated_out = build_readme_summary_replaced(oss.str(), merged_out.size(), total_cheats);
    return true;
}

bool remove_readme_entries(const std::string& readme_text, const std::vector<std::string>& filenames_to_remove, std::string& updated_out) {
    ParsedReadmeTable tbl = parse_readme_table(readme_text);
    if (tbl.data_start < 0) {
        updated_out = readme_text;
        return false;
    }
    std::set<std::string> rem_set;
    for (const auto& fn : filenames_to_remove) rem_set.insert(to_lower_copy(fn));

    std::vector<ReadmeRow> remaining;
    for (const auto& r : tbl.rows) {
        if (rem_set.find(to_lower_copy(r.filename)) == rem_set.end()) {
            remaining.push_back(r);
        }
    }
    if (remaining.size() == tbl.rows.size()) {
        updated_out = readme_text;
        return true;
    }

    std::sort(remaining.begin(), remaining.end(), [](const ReadmeRow& a, const ReadmeRow& b) {
        std::string ta = to_upper_copy(a.title_id), tb = to_upper_copy(b.title_id);
        if (ta != tb) return ta < tb;
        if (a.version != b.version) return a.version < b.version;
        return to_lower_copy(a.filename) < to_lower_copy(b.filename);
    });

    std::vector<std::string> new_table_lines;
    size_t total_cheats = 0;
    for (const auto& r : remaining) {
        if (!r.cheats.empty() && std::all_of(r.cheats.begin(), r.cheats.end(), [](unsigned char c) { return std::isdigit(c); })) {
            try { total_cheats += static_cast<size_t>(std::stoul(r.cheats)); } catch (...) {}
        }
        std::string sub = get_remote_dir_for_file(r.filename);
        std::string link = "[" + r.filename + "](" + sub + "/" + r.filename + ")";
        new_table_lines.push_back("| " + r.game_en + " | " + r.game_ko + " | " + r.title_id + " | " + r.version + " | " + r.cheats + " | " + link + " |");
    }

    auto lines = split_lines_keep_empty(readme_text);
    std::ostringstream oss;
    for (int i = 0; i < tbl.data_start; ++i) oss << lines[i] << "\n";
    for (const auto& tl : new_table_lines) oss << tl << "\n";
    for (int i = tbl.data_end; i < static_cast<int>(lines.size()); ++i) {
        oss << lines[i];
        if (i + 1 < static_cast<int>(lines.size()) || (!readme_text.empty() && readme_text.back() == '\n')) oss << "\n";
    }
    updated_out = build_readme_summary_replaced(oss.str(), remaining.size(), total_cheats);
    return true;
}

std::vector<TrainerCatalogItem> fetch_trainer_catalog(
    const std::vector<std::string>& known_files,
    const std::string& meta_cache_path
) {
    std::set<std::string> known_set;
    for (const auto& kf : known_files) known_set.insert(to_lower_copy(kf));

    std::map<std::string, TrainerCatalogItem> by_file;

    try {
        auto rb = fetch_url_bytes(raw_base_url() + "/README.md", 15);
        std::string rtext(rb.begin(), rb.end());
        ParsedReadmeTable tbl = parse_readme_table(rtext);
        for (const auto& row : tbl.rows) {
            TrainerCatalogItem item;
            item.game_en = row.game_en;
            item.game_ko = row.game_ko;
            item.title_id = row.title_id;
            item.version = row.version;
            item.cheats = row.cheats;
            item.filename = row.filename;
            item.remote_path = row.remote_path;
            by_file[to_lower_copy(row.filename)] = std::move(item);
        }
    } catch (...) {}

    bool catalog_loaded = false;
    try {
        auto cb = fetch_url_bytes(raw_base_url() + "/" + CATALOG_FILE, 12);
        std::string ctext(cb.begin(), cb.end());
        JsonValue cat_json;
        if (JsonValue::parse(ctext, cat_json) && cat_json.is_object() && cat_json.get("items").is_object()) {
            const auto& items_obj = cat_json.get("items").as_object();
            if (!items_obj.empty()) catalog_loaded = true;
            for (const auto& [fname, meta] : items_obj) {
                std::string key = to_lower_copy(fname);
                auto it = by_file.find(key);
                if (it != by_file.end()) {
                    it->second.uploaded_at = meta.get_string("uploaded_at");
                    std::string ge = meta.get_string("game_en");
                    if (!ge.empty() && ge != "-") it->second.game_en = ge;
                    std::string gk = meta.get_string("game_ko");
                    if (!gk.empty() && gk != "-") it->second.game_ko = gk;
                    std::string ch = meta.get_string("cheats");
                    if (!ch.empty() && trim_copy(ch) != "-") it->second.cheats = ch;
                    if (meta.get("cheat_titles").is_array()) {
                        it->second.cheat_titles.clear();
                        for (const auto& t : meta.get("cheat_titles").as_array()) {
                            std::string ts = t.as_string();
                            if (!ts.empty()) it->second.cheat_titles.push_back(ts);
                        }
                    }
                } else {
                    TrainerCatalogItem item;
                    item.game_en = meta.get_string("game_en", "-");
                    item.game_ko = meta.get_string("game_ko", "-");
                    item.title_id = meta.get_string("title_id", "-");
                    item.version = meta.get_string("version", "-");
                    item.cheats = meta.get_string("cheats", "-");
                    item.filename = fname;
                    item.uploaded_at = meta.get_string("uploaded_at");
                    if (meta.get("cheat_titles").is_array()) {
                        for (const auto& t : meta.get("cheat_titles").as_array()) {
                            std::string ts = t.as_string();
                            if (!ts.empty()) item.cheat_titles.push_back(ts);
                        }
                    }
                    by_file[key] = std::move(item);
                }
            }
        }
    } catch (...) {}

    try {
        auto ab = fetch_url_bytes(api_base_url() + "/contents/" + MC4_DIR + "?ref=" + BRANCH, 10);
        JsonValue files_j;
        if (JsonValue::parse(std::string(ab.begin(), ab.end()), files_j) && files_j.is_array()) {
            for (const auto& f : files_j.as_array()) {
                std::string name = f.get_string("name");
                if (name.size() < 4 || to_lower_copy(name.substr(name.size() - 4)) != ".mc4") continue;
                std::string key = to_lower_copy(name);
                if (by_file.find(key) == by_file.end()) {
                    std::string tid, ver, ext;
                    if (!match_trainer_filename(name, tid, ver, ext)) { tid = "-"; ver = "-"; }
                    TrainerCatalogItem item;
                    item.game_en = "-";
                    item.game_ko = "-";
                    item.title_id = tid;
                    item.version = ver;
                    item.cheats = "-";
                    item.filename = name;
                    by_file[key] = std::move(item);
                }
            }
        }
    } catch (...) {}

    if (!catalog_loaded) {
        try {
            auto cb = fetch_url_bytes(api_base_url() + "/commits?sha=" + BRANCH + "&per_page=5", 10);
            JsonValue commits_j;
            if (JsonValue::parse(std::string(cb.begin(), cb.end()), commits_j) && commits_j.is_array()) {
                const auto& arr = commits_j.as_array();
                for (size_t i = 0; i < std::min<size_t>(3, arr.size()); ++i) {
                    std::string sha = arr[i].get_string("sha");
                    std::string c_date = arr[i].get("commit").get("committer").get_string("date");
                    if (sha.empty()) continue;
                    auto db = fetch_url_bytes(api_base_url() + "/commits/" + sha, 10);
                    JsonValue det_j;
                    if (JsonValue::parse(std::string(db.begin(), db.end()), det_j) && det_j.get("files").is_array()) {
                        std::vector<std::string> mc4s;
                        for (const auto& f : det_j.get("files").as_array()) {
                            std::string fn = f.get_string("filename");
                            if (fn.rfind(std::string(MC4_DIR) + "/", 0) == 0 && to_lower_copy(fn).ends_with(".mc4")) {
                                size_t sl = fn.find_last_of('/');
                                mc4s.push_back(sl == std::string::npos ? fn : fn.substr(sl + 1));
                            }
                        }
                        if (!mc4s.empty() && mc4s.size() <= 25) {
                            for (const auto& fn : mc4s) {
                                std::string k = to_lower_copy(fn);
                                if (by_file.count(k) && by_file[k].uploaded_at.empty()) by_file[k].uploaded_at = c_date;
                            }
                        }
                    }
                }
            }
        } catch (...) {}
    }

    // 동일 Title ID를 가진 다른 항목이 이미 게임명을 갖고 있으면 자동 채움 + 로컬 메타 캐시 병합
    std::map<std::string, std::pair<std::string, std::string>> tid_names;
    for (const auto& [k, it] : by_file) {
        std::string tid = to_upper_copy(trim_copy(it.title_id));
        if (tid.empty() || tid == "-") continue;
        auto& p = tid_names[tid];
        if (p.first.empty() && !it.game_en.empty() && it.game_en != "-") p.first = it.game_en;
        if (p.second.empty() && !it.game_ko.empty() && it.game_ko != "-") p.second = it.game_ko;
    }

    JsonValue local_cache;
    bool has_local_cache = false;
    if (!meta_cache_path.empty()) {
#ifdef _WIN32
        std::ifstream ifs(fs::path(std::u8string(meta_cache_path.begin(), meta_cache_path.end())), std::ios::binary);
#else
        std::ifstream ifs(meta_cache_path, std::ios::binary);
#endif
        if (ifs) {
            std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            if (JsonValue::parse(raw, local_cache) && local_cache.is_object()) has_local_cache = true;
        }
    }

    for (auto& [k, it] : by_file) {
        std::string tid = to_upper_copy(trim_copy(it.title_id));
        if (!tid.empty() && tid != "-" && tid_names.count(tid)) {
            if (it.game_en.empty() || it.game_en == "-") {
                if (!tid_names[tid].first.empty()) it.game_en = tid_names[tid].first;
            }
            if (it.game_ko.empty() || it.game_ko == "-") {
                if (!tid_names[tid].second.empty()) it.game_ko = tid_names[tid].second;
            }
        }
        if (has_local_cache && local_cache.contains(k)) {
            const auto& cm = local_cache.get(k);
            if ((it.game_en.empty() || it.game_en == "-") && !cm.get_string("game_en").empty() && cm.get_string("game_en") != "-") {
                it.game_en = cm.get_string("game_en");
            }
            if ((it.game_ko.empty() || it.game_ko == "-") && !cm.get_string("game_ko").empty() && cm.get_string("game_ko") != "-") {
                it.game_ko = cm.get_string("game_ko");
            }
            if ((it.cheats.empty() || it.cheats == "-") && !cm.get_string("cheats").empty() && cm.get_string("cheats") != "-") {
                it.cheats = cm.get_string("cheats");
            }
            if (it.cheat_titles.empty() && cm.get("cheat_titles").is_array()) {
                for (const auto& t : cm.get("cheat_titles").as_array()) {
                    std::string ts = t.as_string();
                    if (!ts.empty()) it.cheat_titles.push_back(ts);
                }
            }
        }
    }

    double cutoff = static_cast<double>(now_epoch_sec()) - static_cast<double>(NEW_DAYS_THRESHOLD) * 86400.0;
    std::vector<TrainerCatalogItem> catalog;
    catalog.reserve(by_file.size());
    for (auto& [key, item] : by_file) {
        double ts = 0.0;
        bool has_dt = parse_iso_utc(item.uploaded_at, ts);
        bool is_recent = has_dt && ts >= cutoff;
        bool is_newly_seen = !known_set.empty() && known_set.find(key) == known_set.end();
        item.is_new = is_recent || is_newly_seen;
        item.sort_ts = has_dt ? ts : 0.0;
        catalog.push_back(std::move(item));
    }

    std::sort(catalog.begin(), catalog.end(), [](const TrainerCatalogItem& a, const TrainerCatalogItem& b) {
        if (a.is_new != b.is_new) return a.is_new > b.is_new;
        if (a.sort_ts != b.sort_ts) return a.sort_ts > b.sort_ts;
        std::string ta = to_upper_copy(a.title_id), tb = to_upper_copy(b.title_id);
        if (ta != tb) return ta < tb;
        if (a.version != b.version) return a.version < b.version;
        return to_lower_copy(a.filename) < to_lower_copy(b.filename);
    });
    return catalog;
}

bool enrich_trainer_item_from_remote(TrainerCatalogItem& item) {
    bool changed = false;
    try {
        if (item.cheat_titles.empty() || item.cheats.empty() || item.cheats == "-" ||
            item.game_en.empty() || item.game_en == "-" || item.game_ko.empty() || item.game_ko == "-") {
            std::string url = raw_base_url() + "/" + url_encode_path(get_remote_path_for_item(item.filename, item.remote_path));
            auto raw = fetch_url_bytes(url, 12);
            ParsedTrainer pt = parse_trainer_bytes(raw, item.filename);
            if ((item.title_id.empty() || item.title_id == "-") && !pt.title_id.empty()) {
                item.title_id = pt.title_id;
                changed = true;
            }
            if ((item.version.empty() || item.version == "-") && !pt.version.empty()) {
                item.version = pt.version;
                changed = true;
            }
            if (!pt.cheat_titles.empty()) {
                item.cheat_titles = pt.cheat_titles;
                if (item.cheats.empty() || item.cheats == "-") {
                    item.cheats = std::to_string(pt.cheat_titles.size());
                }
                changed = true;
            }
            if (!pt.game.empty()) {
                if (has_korean(pt.game)) {
                    if (item.game_ko.empty() || item.game_ko == "-") { item.game_ko = pt.game; changed = true; }
                } else {
                    if (item.game_en.empty() || item.game_en == "-") { item.game_en = pt.game; changed = true; }
                }
            }
        }
        std::string ge = (item.game_en == "-") ? "" : item.game_en;
        std::string ko = (item.game_ko == "-") ? "" : item.game_ko;
        if (ge.empty() || ko.empty()) {
            std::string tid = (item.title_id == "-") ? "" : item.title_id;
            lookup_game_by_title_id(tid, ge, ko);
            if (!ge.empty() && (item.game_en.empty() || item.game_en == "-")) { item.game_en = ge; changed = true; }
            if (!ko.empty() && (item.game_ko.empty() || item.game_ko == "-")) { item.game_ko = ko; changed = true; }
        }
    } catch (...) {}
    return changed;
}

std::vector<uint8_t> fetch_official_icon_bytes(
    const std::string& title_id,
    const std::string& game_en,
    const std::vector<std::string>& cache_dirs
) {
    std::string raw_key = to_upper_copy(!title_id.empty() ? title_id : (!game_en.empty() ? game_en : "unknown"));
    std::string safe_key;
    for (unsigned char c : raw_key) {
        safe_key += (std::isalnum(c) || c == '_' || c == '-') ? static_cast<char>(c) : '_';
    }

    for (const auto& dir : cache_dirs) {
        if (dir.empty()) continue;
        std::error_code ec;
        fs::path cp = fs::path(dir) / (safe_key + ".img");
        if (fs::exists(cp, ec) && fs::file_size(cp, ec) > 100) {
            std::ifstream ifs(cp, std::ios::binary);
            if (ifs) {
                return std::vector<uint8_t>((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            }
        }
    }

    std::vector<uint8_t> img_bytes;
    std::string tid = to_upper_copy(trim_copy(title_id));
    if (tid.rfind("PPSA", 0) == 0 || tid.rfind("CUSA", 0) == 0) {
        std::string host = (tid.rfind("PPSA", 0) == 0) ? "https://prosperopatches.com" : "https://orbispatches.com";
        try {
            auto hb = fetch_url_bytes(host + "/" + tid, 8);
            std::string html_str(hb.begin(), hb.end());
            static const std::regex og1(R"(<meta[^>]+property=["']og:image["'][^>]+content=["']([^"']+)["'])", std::regex::icase);
            static const std::regex og2(R"(<meta[^>]+content=["']([^"']+)["'][^>]+property=["']og:image["'])", std::regex::icase);
            std::smatch m;
            if ((std::regex_search(html_str, m, og1) || std::regex_search(html_str, m, og2)) && m.size() >= 2) {
                std::string img_url = trim_copy(m[1].str());
                if (img_url.rfind("//", 0) == 0) img_url = "https:" + img_url;
                else if (!img_url.empty() && img_url[0] == '/') img_url = host + img_url;
                if (to_lower_copy(img_url).find("logo") == std::string::npos && img_url.rfind("http", 0) == 0) {
                    auto cand = fetch_url_bytes(img_url, 8);
                    if (cand.size() > 500) img_bytes = std::move(cand);
                }
            }
        } catch (...) {}
    }

    if (img_bytes.empty() && !game_en.empty() && game_en != "-") {
        static const std::regex clean_re(R"([:™®©])");
        std::string clean_term = trim_copy(std::regex_replace(game_en, clean_re, " "));
        try {
            auto raw = fetch_url_bytes("https://store.steampowered.com/api/storesearch/?term=" + url_encode(clean_term) + "&l=english&cc=US", 8);
            JsonValue data;
            if (JsonValue::parse(std::string(raw.begin(), raw.end()), data) && data.get("items").is_array()) {
                const auto& items = data.get("items").as_array();
                if (!items.empty()) {
                    std::string img_url = items[0].get_string("tiny_image");
                    if (img_url.rfind("http", 0) == 0) {
                        auto cand = fetch_url_bytes(img_url, 8);
                        if (cand.size() > 500) img_bytes = std::move(cand);
                    }
                }
            }
        } catch (...) {}
    }

    if (!img_bytes.empty() && !cache_dirs.empty() && !cache_dirs[0].empty()) {
        try {
            std::error_code ec;
            fs::create_directories(cache_dirs[0], ec);
            std::ofstream ofs(fs::path(cache_dirs[0]) / (safe_key + ".img"), std::ios::binary);
            if (ofs) ofs.write(reinterpret_cast<const char*>(img_bytes.data()), static_cast<std::streamsize>(img_bytes.size()));
        } catch (...) {}
    }
    return img_bytes;
}

std::string resolve_remote_payload_url() {
    std::string fallback = repo_html_url() + "/releases/download/" + PAYLOAD_TAG + "/" + PAYLOAD_FILENAME;
    try {
        auto raw = fetch_url_bytes(api_base_url() + "/releases", 10);
        JsonValue rels;
        if (JsonValue::parse(std::string(raw.begin(), raw.end()), rels) && rels.is_array()) {
            std::string legacy_url;
            for (const auto& rel : rels.as_array()) {
                if (rel.get_bool("draft", false)) continue;
                for (const auto& asset : rel.get("assets").as_array()) {
                    std::string low = to_lower_copy(asset.get_string("name"));
                    std::string u = asset.get_string("browser_download_url");
                    if (u.empty()) continue;
                    if (low == to_lower_copy(PAYLOAD_FILENAME)) return u;
                    if (legacy_url.empty() && low == "ps5_trainer.elf") legacy_url = u;
                }
            }
            if (!legacy_url.empty()) return legacy_url;
        }
    } catch (...) {}
    return fallback;
}

namespace {
std::string extract_version_from_tag_or_name(const std::string& tag, const std::string& name) {
    static const std::regex vre(R"(v?(\d+(?:\.\d+)+))");
    std::smatch m;
    if (std::regex_search(tag, m, vre) && m.size() >= 2) return m[1].str();
    if (std::regex_search(name, m, vre) && m.size() >= 2) return m[1].str();
    return "";
}
} // namespace

bool fetch_latest_win_downloader_update(UpdateReleaseInfo& out) {
    bool found = false;
    try {
        auto raw = fetch_url_bytes(api_base_url() + "/releases", 10);
        JsonValue rels;
        if (JsonValue::parse(std::string(raw.begin(), raw.end()), rels) && rels.is_array()) {
            for (const auto& rel : rels.as_array()) {
                if (!rel.is_object() || rel.get_bool("draft", false)) continue;
                std::string tag = rel.get_string("tag_name");
                std::string name = rel.get_string("name");
                std::string exe_url, exe_name;
                for (const auto& a : rel.get("assets").as_array()) {
                    std::string an = a.get_string("name");
                    std::string low = to_lower_copy(an);
                    if (low.ends_with(".exe") && low.find("downloader") != std::string::npos) {
                        exe_url = a.get_string("browser_download_url");
                        exe_name = an;
                        break;
                    }
                }
                if (to_lower_copy(tag).rfind("downloader-v", 0) != 0 && exe_url.empty()) continue;
                std::string ver = extract_version_from_tag_or_name(tag, name);
                if (ver.empty()) continue;
                auto vt = parse_version_tuple(ver);
                if (!found || compare_version_tuples(vt, out.ver_tuple) > 0) {
                    found = true;
                    out.version = ver;
                    out.ver_tuple = vt;
                    out.download_url = exe_url;
                    out.asset_name = exe_name.empty() ? "GDJ_PS5_Trainer_Downloader.exe" : exe_name;
                    out.release_url = rel.get_string("html_url");
                    out.notes = trim_copy(rel.get_string("body"));
                }
            }
        }
    } catch (...) {}

    try {
        auto raw = fetch_url_bytes(raw_base_url() + "/" + WIN_VERSION_FILE, 8);
        JsonValue meta;
        if (JsonValue::parse(std::string(raw.begin(), raw.end()), meta) && meta.is_object()) {
            std::string ver = meta.get_string("version");
            while (!ver.empty() && (ver[0] == 'v' || ver[0] == 'V')) ver.erase(0, 1);
            if (!ver.empty()) {
                auto vt = parse_version_tuple(ver);
                if (!found || compare_version_tuples(vt, out.ver_tuple) > 0) {
                    found = true;
                    out.version = ver;
                    out.ver_tuple = vt;
                    out.download_url = meta.get_string("download_url");
                    out.asset_name = meta.get_string("asset_name", "GDJ_PS5_Trainer_Downloader.exe");
                    out.release_url = meta.get_string("release_url");
                    out.notes = trim_copy(meta.get_string("notes"));
                }
            }
        }
    } catch (...) {}

    return found;
}

bool fetch_latest_mac_downloader_update(bool is_intel_mac, UpdateReleaseInfo& out) {
    bool found = false;
    auto score_asset = [is_intel_mac](const std::string& aname, const std::string& pref_ext) {
        std::string low = to_lower_copy(aname);
        int s = 0;
        if (low.ends_with(pref_ext)) s += 10;
        bool a_intel = low.find("intel") != std::string::npos || low.find("x86_64") != std::string::npos || low.find("x64") != std::string::npos;
        bool a_arm = low.find("arm64") != std::string::npos || low.find("applesilicon") != std::string::npos || low.find("silicon") != std::string::npos;
        if (is_intel_mac) {
            if (a_intel || low.find("universal") != std::string::npos) s += 5;
            else if (!a_arm) s += 2;
        } else {
            if (a_arm || low.find("universal") != std::string::npos) s += 5;
            else if (!a_intel) s += 4;
        }
        return s;
    };

    try {
        auto raw = fetch_url_bytes(api_base_url() + "/releases", 10);
        JsonValue rels;
        if (JsonValue::parse(std::string(raw.begin(), raw.end()), rels) && rels.is_array()) {
            for (const auto& rel : rels.as_array()) {
                if (!rel.is_object() || rel.get_bool("draft", false)) continue;
                std::string tag = rel.get_string("tag_name");
                std::string name = rel.get_string("name");

                std::string best_dmg_url, best_dmg_name, best_zip_url, best_zip_name;
                int best_dmg_sc = -1, best_zip_sc = -1;
                for (const auto& a : rel.get("assets").as_array()) {
                    std::string an = a.get_string("name");
                    std::string low = to_lower_copy(an);
                    bool is_mac = low.ends_with(".dmg") || (low.ends_with(".zip") && (low.find("mac") != std::string::npos || low.find("darwin") != std::string::npos));
                    if (!is_mac || (low.find("downloader") == std::string::npos && low.find("gdj") == std::string::npos)) continue;
                    if (low.ends_with(".dmg")) {
                        int sc = score_asset(an, ".dmg");
                        if (sc > best_dmg_sc) { best_dmg_sc = sc; best_dmg_name = an; best_dmg_url = a.get_string("browser_download_url"); }
                    } else if (low.ends_with(".zip")) {
                        int sc = score_asset(an, ".zip");
                        if (sc > best_zip_sc) { best_zip_sc = sc; best_zip_name = an; best_zip_url = a.get_string("browser_download_url"); }
                    }
                }
                if (to_lower_copy(tag).rfind("downloader-mac-v", 0) != 0 && best_dmg_url.empty() && best_zip_url.empty()) continue;
                std::string ver = extract_version_from_tag_or_name(tag, name);
                if (ver.empty()) continue;
                auto vt = parse_version_tuple(ver);
                if (!found || compare_version_tuples(vt, out.ver_tuple) > 0) {
                    found = true;
                    out.version = ver;
                    out.ver_tuple = vt;
                    out.dmg_url = best_dmg_url;
                    out.dmg_name = best_dmg_name;
                    out.zip_url = best_zip_url;
                    out.zip_name = best_zip_name;
                    out.download_url = !best_dmg_url.empty() ? best_dmg_url : best_zip_url;
                    out.asset_name = !best_dmg_name.empty() ? best_dmg_name : (!best_zip_name.empty() ? best_zip_name : "GDJ_PS5_Trainer_Downloader_Mac.dmg");
                    out.release_url = rel.get_string("html_url");
                    out.notes = trim_copy(rel.get_string("body"));
                }
            }
        }
    } catch (...) {}

    try {
        auto raw = fetch_url_bytes(raw_base_url() + "/" + MAC_VERSION_FILE, 8);
        JsonValue meta;
        if (JsonValue::parse(std::string(raw.begin(), raw.end()), meta) && meta.is_object()) {
            std::string ver = meta.get_string("version");
            while (!ver.empty() && (ver[0] == 'v' || ver[0] == 'V')) ver.erase(0, 1);
            if (!ver.empty()) {
                auto vt = parse_version_tuple(ver);
                if (!found || compare_version_tuples(vt, out.ver_tuple) > 0) {
                    found = true;
                    out.version = ver;
                    out.ver_tuple = vt;
                    std::string dmg_u = (is_intel_mac && !meta.get_string("intel_dmg_url").empty())
                        ? meta.get_string("intel_dmg_url")
                        : (!meta.get_string("dmg_url").empty() ? meta.get_string("dmg_url") : meta.get_string("download_url"));
                    std::string zip_u = (is_intel_mac && !meta.get_string("intel_zip_url").empty())
                        ? meta.get_string("intel_zip_url")
                        : meta.get_string("zip_url");
                    out.dmg_url = dmg_u;
                    out.dmg_name = meta.get_string("dmg_name", "GDJ_PS5_Trainer_Downloader_Mac.dmg");
                    out.zip_url = zip_u;
                    out.zip_name = meta.get_string("zip_name", "GDJ_PS5_Trainer_Downloader_Mac.zip");
                    out.download_url = !dmg_u.empty() ? dmg_u : zip_u;
                    out.asset_name = meta.get_string("asset_name", "GDJ_PS5_Trainer_Downloader_Mac.dmg");
                    out.release_url = meta.get_string("release_url");
                    out.notes = trim_copy(meta.get_string("notes"));
                }
            }
        }
    } catch (...) {}

    return found;
}

namespace {
std::string clean_fetched_title(const std::string& raw_title, const std::string& title_id) {
    if (raw_title.empty()) return "";
    std::string t = trim_copy(html_unescape(raw_title));
    {
        static const std::regex suffix_re(R"(\s*[|\-–—]\s*(PROSPEROpatches|ORBISpatches|PS5|PS4).*$)", std::regex::icase);
        t = trim_copy(std::regex_replace(t, suffix_re, ""));
    }
    if (!title_id.empty()) {
        std::regex tid_re("\\s*\\(?" + title_id + "\\)?\\s*", std::regex::icase);
        t = trim_copy(std::regex_replace(t, tid_re, " "));
    }
    {
        static const std::regex sym_re(R"([™®©])");
        t = trim_copy(std::regex_replace(t, sym_re, ""));
    }
    while (!t.empty() && (t.back() == '-' || t.back() == '|' || t.back() == ' ')) t.pop_back();
    std::string low = to_lower_copy(t);
    if (t.empty() || low == "prosperopatches" || low == "orbispatches" || low == "not found" || low == "404" || low == "404 not found") {
        return "";
    }
    return t;
}
} // namespace

std::string lookup_title_from_patches(const std::string& title_id) {
    std::string tid = to_upper_copy(trim_copy(title_id));
    std::string url;
    if (tid.rfind("PPSA", 0) == 0) url = "https://prosperopatches.com/" + tid;
    else if (tid.rfind("CUSA", 0) == 0) url = "https://orbispatches.com/" + tid;
    else return "";

    try {
        auto raw = fetch_url_bytes(url, 8, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) GDJ-PS5-Trainer-Uploader/2.0");
        std::string page(raw.begin(), raw.end());
        static const std::regex pats[] = {
            std::regex(R"(<meta[^>]+property=["']og:title["'][^>]+content=["']([^"']+)["'])", std::regex::icase),
            std::regex(R"(<meta[^>]+content=["']([^"']+)["'][^>]+property=["']og:title["'])", std::regex::icase),
            std::regex(R"(<h1[^>]*>([^<]+)</h1>)", std::regex::icase),
            std::regex(R"(<title[^>]*>([^<]+)</title>)", std::regex::icase),
        };
        for (const auto& re : pats) {
            std::smatch m;
            if (std::regex_search(page, m, re) && m.size() >= 2) {
                std::string cleaned = clean_fetched_title(m[1].str(), tid);
                if (!cleaned.empty()) return cleaned;
            }
        }
    } catch (...) {}
    return "";
}

void lookup_counterpart_name(std::string& game_en, std::string& game_ko) {
    static const std::regex sym_re(R"([™®©])");
    static const std::regex clean_re(R"([:™®©])");
    if (!game_en.empty() && game_ko.empty()) {
        try {
            std::string q = url_encode(trim_copy(std::regex_replace(game_en, clean_re, " ")));
            auto raw = fetch_url_bytes("https://store.steampowered.com/api/storesearch/?term=" + q + "&l=koreana&cc=KR", 7);
            JsonValue j;
            if (JsonValue::parse(std::string(raw.begin(), raw.end()), j) && j.get("items").is_array()) {
                const auto& arr = j.get("items").as_array();
                if (!arr.empty()) {
                    std::string nm = trim_copy(std::regex_replace(arr[0].get_string("name"), sym_re, ""));
                    if (!nm.empty()) game_ko = nm;
                }
            }
        } catch (...) {}
    } else if (!game_ko.empty() && game_en.empty()) {
        try {
            std::string q = url_encode(trim_copy(game_ko));
            auto raw = fetch_url_bytes("https://store.steampowered.com/api/storesearch/?term=" + q + "&l=english&cc=US", 7);
            JsonValue j;
            if (JsonValue::parse(std::string(raw.begin(), raw.end()), j) && j.get("items").is_array()) {
                const auto& arr = j.get("items").as_array();
                if (!arr.empty()) {
                    std::string nm = trim_copy(std::regex_replace(arr[0].get_string("name"), sym_re, ""));
                    if (!nm.empty()) game_en = nm;
                }
            }
        } catch (...) {}
    }
}

void lookup_game_by_title_id(const std::string& title_id, std::string& game_en, std::string& game_ko) {
    if ((game_en.empty() || game_ko.empty()) && !title_id.empty()) {
        std::string found = lookup_title_from_patches(title_id);
        if (!found.empty()) {
            if (has_korean(found)) {
                if (game_ko.empty()) game_ko = found;
            } else {
                if (game_en.empty()) game_en = found;
            }
        }
    }
    lookup_counterpart_name(game_en, game_ko);
}

} // namespace gdj
