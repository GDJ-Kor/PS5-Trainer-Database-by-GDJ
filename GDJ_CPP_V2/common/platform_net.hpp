#pragma once
// 플랫폼별 네이티브 HTTP/HTTPS 및 FTP 네트워크 추상화 인터페이스
// Windows: WinHTTP + Winsock2
// macOS  : Foundation NSURLSession + POSIX BSD Socket
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace gdj {

struct HttpResponse {
    int status_code = 0;
    std::vector<uint8_t> body;
    std::string content_length;
    std::string error;
    bool ok() const { return error.empty() && status_code >= 200 && status_code < 300; }
};

struct HttpRequest {
    std::string method = "GET";
    std::string url;
    std::map<std::string, std::string> headers;
    std::vector<uint8_t> body;
    int timeout_sec = 20;
};

// 동기 HTTP/HTTPS 요청 (OS 네이티브 TLS 인증서 + 리다이렉트 자동 처리)
HttpResponse http_request(const HttpRequest& req);

// 파일 스트리밍 다운로드 (진행률 콜백 지원)
bool http_download_file(
    const std::string& url,
    const std::string& out_path,
    const std::string& user_agent,
    std::function<void(uint64_t done, uint64_t total)> on_progress,
    std::string& err_out,
    int timeout_sec = 180
);

// PS5 FTP 연결 테스트 (익명 로그인 + welcome 메시지 반환)
bool ftp_test_connection(const std::string& ip, int port, std::string& welcome_out, std::string& err_out);

// PS5 FTP 일괄 업로드 (디렉터리 자동 생성 + PASV/STOR)
struct FtpUploadItem {
    std::string filename;
    std::vector<uint8_t> data;
};
bool ftp_upload_batch(
    const std::string& ip,
    int port,
    const std::string& remote_dir,
    const std::vector<FtpUploadItem>& items,
    std::function<void(size_t index, size_t total, const std::string& filename, bool ok, const std::string& msg)> on_item_done,
    std::string& fatal_err
);

} // namespace gdj
