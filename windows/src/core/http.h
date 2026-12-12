// PixelMon – winziger HTTP-Server nur fuer 127.0.0.1 (Winsock/POSIX), ohne Threads
#pragma once
#include <string>
#include <map>
#include <vector>
#include <functional>
#include <cstdint>

struct HttpRequest {
  std::string method, path, body;
  std::map<std::string, std::string> params;    // Query + Formular-Body
  std::map<std::string, std::string> headers;   // Namen in Kleinbuchstaben
};

struct HttpResponse {
  int status = 200;
  std::string type = "application/json; charset=utf-8";
  std::string body;
};

class HttpServer {
 public:
  using Handler = std::function<void(const HttpRequest&, HttpResponse&)>;
  ~HttpServer() { stop(); }
  bool start(Handler h);      // bindet an 127.0.0.1 mit freiem Port
  void stop();
  void poll();                // nicht blockierend, regelmaessig aufrufen
  bool running() const { return listen_ != kInvalid; }
  int port() const { return port_; }

 private:
#ifdef _WIN32
  typedef uintptr_t sock_t;
#else
  typedef int sock_t;
#endif
  static const sock_t kInvalid;
  struct Client { sock_t s; std::string in, out; size_t sent; bool done, rdClosed; uint64_t t0; };
  sock_t listen_ = kInvalid;
  int port_ = 0;
  Handler handler_;
  std::vector<Client> clients_;
  bool tryParse(Client& c);
};

std::string urlDecode(const std::string& s);
