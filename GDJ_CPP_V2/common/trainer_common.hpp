#pragma once
// GDJ PS5 Trainer 업로더 & 다운로더 V2.0 공통 비즈니스 로직
#include "json.hpp"
#include "mc4_parser.hpp"
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace gdj {

inline constexpr const char* CPP_APP_VERSION = "2.0";
inline constexpr const char* REPO_OWNER = "GDJ-Kor";
inline constexpr const char* REPO_NAME = "PS5-Trainer-Database-by-GDJ";
inline constexpr const char* BRANCH = "main";
inline constexpr const char* MC4_DIR = "mc4";
inline constexpr const char* CATALOG_FILE = "catalog.json";
inline constexpr const char* WIN_VERSION_FILE = "downloader_version.json";
inline constexpr const char* MAC_VERSION_FILE = "downloader_mac_version.json";
inline constexpr const char* PAYLOAD_TAG = "ps5-trainer-v3.1";
inline constexpr const char* PAYLOAD_FILENAME = "GDJ_PS5_Trainer_V3.1.elf";
inline constexpr int NEW_DAYS_THRESHOLD = 14;

inline std::string raw_base_url() {
    return std::string("https://raw.githubusercontent.com/") + REPO_OWNER + "/" + REPO_NAME + "/" + BRANCH;
}
inline std::string api_base_url() {
    return std::string("https://api.github.com/repos/") + REPO_OWNER + "/" + REPO_NAME;
}
inline std::string repo_html_url() {
    return std::string("https://github.com/") + REPO_OWNER + "/" + REPO_NAME;
}

struct TrainerCatalogItem {
    std::string game_en;
    std::string game_ko;
    std::string title_id;
    std::string version;
    std::string cheats;
    std::vector<std::string> cheat_titles;
    std::string filename;
    std::string remote_path;
    std::string uploaded_at;
    bool is_new = false;
    double sort_ts = 0.0;
};

struct ReadmeRow {
    std::string game_en;
    std::string game_ko;
    std::string title_id;
    std::string version;
    std::string cheats;
    std::string filename;
    std::string remote_path;
};

struct UpdateReleaseInfo {
    std::string version;
    std::vector<int> ver_tuple;
    std::string download_url;
    std::string asset_name;
    std::string dmg_url;
    std::string dmg_name;
    std::string zip_url;
    std::string zip_name;
    std::string release_url;
    std::string notes;
};

// 문자열/시간/해시 유틸
std::string trim_copy(const std::string& s);
std::string to_upper_copy(std::string s);
std::string to_lower_copy(std::string s);
std::string url_encode(const std::string& s);
std::string url_encode_path(const std::string& path);
std::string get_remote_dir_for_file(const std::string& filename);
std::string get_remote_path_for_item(const std::string& filename, const std::string& remote_path = "");

std::string sha1_hex(const uint8_t* data, size_t len);
std::string git_blob_sha1(const std::vector<uint8_t>& data);

int64_t now_epoch_sec();
int64_t now_epoch_ms();
std::string format_iso_utc_now();
std::string format_local_hms_now();
bool parse_iso_utc(const std::string& ts_str, double& out_epoch_sec);

std::vector<int> parse_version_tuple(const std::string& ver_str);
int compare_version_tuples(const std::vector<int>& a, const std::vector<int>& b);

// 파일명 / 항목 검증
bool match_trainer_filename(const std::string& filename, std::string& title_id_out, std::string& version_out, std::string& ext_out);
bool is_valid_title_id(const std::string& tid);
std::vector<std::string> validate_trainer_entry(const std::string& title_id, const std::string& game_en, const std::string& game_ko, const std::string& cheats);

// HTTP / GitHub API 래퍼
std::vector<uint8_t> fetch_url_bytes(const std::string& url, int timeout_sec = 15, const std::string& ua = "GDJ-PS5-Trainer-CPP/2.0");
JsonValue github_api_request(const std::string& method, const std::string& api_path, const std::string& token, const JsonValue* payload = nullptr, int* status_out = nullptr);

// README.md 테이블 파싱 / 갱신 / 삭제
struct ParsedReadmeTable {
    int data_start = -1;
    int data_end = -1;
    std::vector<ReadmeRow> rows;
};
ParsedReadmeTable parse_readme_table(const std::string& readme_text);
bool update_readme_content(const std::string& readme_text, const std::vector<ReadmeRow>& new_entries, std::string& updated_out, std::vector<ReadmeRow>& merged_out);
bool remove_readme_entries(const std::string& readme_text, const std::vector<std::string>& filenames_to_remove, std::string& updated_out);

// 다운로더 카탈로그 / 아이콘 / 페이로드 / 업데이트
std::vector<TrainerCatalogItem> fetch_trainer_catalog(
    const std::vector<std::string>& known_files,
    const std::string& meta_cache_path = ""
);
bool enrich_trainer_item_from_remote(TrainerCatalogItem& item);
std::vector<uint8_t> fetch_official_icon_bytes(
    const std::string& title_id,
    const std::string& game_en,
    const std::vector<std::string>& cache_dirs
);
std::string resolve_remote_payload_url();
bool fetch_latest_win_downloader_update(UpdateReleaseInfo& out);
bool fetch_latest_mac_downloader_update(bool is_intel_mac, UpdateReleaseInfo& out);

// 업로더 품번 / 한영 게임명 자동 조회
std::string lookup_title_from_patches(const std::string& title_id);
void lookup_counterpart_name(std::string& game_en, std::string& game_ko);
void lookup_game_by_title_id(const std::string& title_id, std::string& game_en, std::string& game_ko);

} // namespace gdj
