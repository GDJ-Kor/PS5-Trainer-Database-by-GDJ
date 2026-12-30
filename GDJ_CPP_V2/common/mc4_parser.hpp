#pragma once
// 통합 PS4/PS5 트레이너 파서 (.mc4 / .shn / .json / .xml)
// 외부 암호화 라이브러리 없이 순수 C++20만으로 AES-256-CBC 복호화 및 메타데이터 추출
#include <cstdint>
#include <string>
#include <vector>

namespace gdj {

struct ParsedTrainer {
    std::string game;
    std::string title_id;
    std::string version;
    int cheat_count = 0;
    std::vector<std::string> cheat_titles;
    std::string format;
};

bool has_korean(const std::string& utf8_text);
bool is_supported_trainer_file(const std::string& filename);
std::string html_unescape(const std::string& s);

std::vector<uint8_t> base64_decode(const std::string& input);
std::string base64_encode(const std::vector<uint8_t>& data);

std::string decode_trainer_to_text(const std::vector<uint8_t>& raw_bytes);
ParsedTrainer parse_trainer_bytes(const std::vector<uint8_t>& raw_bytes, const std::string& filename = "");
ParsedTrainer parse_trainer_file(const std::string& filepath);

} // namespace gdj
