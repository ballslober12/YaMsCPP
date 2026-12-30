#pragma once

#include <map>
#include <string>

namespace yam {

using HttpHeaders = std::map<std::string, std::string>;

struct HttpResponse {
    int status = 0;
    std::string body;
    HttpHeaders headers;
    std::string error;

    bool ok() const { return status >= 200 && status < 300 && error.empty(); }
    bool networkError() const { return !error.empty(); }
};

// Small synchronous HTTP(S) client built on top of cpp-httplib + OpenSSL.
class HttpClient {
public:
    explicit HttpClient(std::string user_agent = "YaMusicC++/1.0 (Linux; cpp)");

    void setTimeout(int connectSeconds, int readSeconds);
    void setDefaultHeader(const std::string& key, const std::string& value);
    void removeDefaultHeader(const std::string& key);

    HttpResponse get(const std::string& url, const HttpHeaders& headers = {});
    HttpResponse post(const std::string& url, const std::string& body,
                      const std::string& contentType = "application/x-www-form-urlencoded",
                      const HttpHeaders& headers = {});
    HttpResponse put(const std::string& url, const std::string& body,
                     const std::string& contentType = "application/json", const HttpHeaders& headers = {});
    HttpResponse del(const std::string& url, const std::string& body = {},
                     const std::string& contentType = "application/json", const HttpHeaders& headers = {});
    // Downloads straight to a file (streamed). Returns true on success.
    bool download(const std::string& url, const std::string& path,
                  const HttpHeaders& headers = {}, std::string* error = nullptr);

private:
    HttpResponse request(const std::string& method, const std::string& url,
                         const std::string& body, const std::string& contentType,
                         const HttpHeaders& headers);
    HttpHeaders defaults_;
    int connectTimeout_ = 10;
    int readTimeout_ = 60;
};

} // namespace yam
