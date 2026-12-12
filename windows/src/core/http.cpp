// PixelMon – winziger HTTP-Server nur fuer 127.0.0.1
#include "http.h"
#include <cstring>
#include <cctype>
#include <chrono>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#define CLOSESOCK closesocket
static bool wouldBlock() { return WSAGetLastError() == WSAEWOULDBLOCK; }
static void setNonBlocking(uintptr_t s) { u_long on = 1; ioctlsocket((SOCKET)s, FIONBIO, &on); }
const HttpServer::sock_t HttpServer::kInvalid = (HttpServer::sock_t)INVALID_SOCKET;
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#define CLOSESOCK ::close
static bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK; }
static void setNonBlocking(int s) { fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK); }
const HttpServer::sock_t HttpServer::kInvalid = -1;
#endif

static uint64_t nowMs() {
  return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string urlDecode(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '+') o += ' ';
    else if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
      o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
      i += 2;
    } else o += s[i];
  }
  return o;
}

static void parseParams(const std::string& q, std::map<std::string, std::string>& out) {
  size_t i = 0;
  while (i <= q.size()) {
    size_t amp = q.find('&', i);
    if (amp == std::string::npos) amp = q.size();
    std::string kv = q.substr(i, amp - i);
    if (!kv.empty()) {
      size_t eq = kv.find('=');
      if (eq == std::string::npos) out[urlDecode(kv)] = "";
      else out[urlDecode(kv.substr(0, eq))] = urlDecode(kv.substr(eq + 1));
    }
    i = amp + 1;
  }
}

bool HttpServer::start(Handler h) {
  stop();
#ifdef _WIN32
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
  handler_ = h;
  sock_t s = (sock_t)socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == kInvalid) return false;
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = 0;
  if (bind(s, (sockaddr*)&a, sizeof a) != 0 || listen(s, 8) != 0) { CLOSESOCK(s); return false; }
  socklen_t len = sizeof a;
  getsockname(s, (sockaddr*)&a, &len);
  port_ = ntohs(a.sin_port);
  setNonBlocking(s);
  listen_ = s;
  return true;
}

void HttpServer::stop() {
  for (auto& c : clients_) CLOSESOCK(c.s);
  clients_.clear();
  if (listen_ != kInvalid) CLOSESOCK(listen_);
  listen_ = kInvalid;
  port_ = 0;
}

bool HttpServer::tryParse(Client& c) {
  size_t he = c.in.find("\r\n\r\n");
  if (he == std::string::npos) return c.in.size() > 16384;   // zu gross -> verwerfen
  HttpRequest r;
  size_t le = c.in.find("\r\n");
  std::string first = c.in.substr(0, le);
  size_t sp1 = first.find(' '), sp2 = first.rfind(' ');
  if (sp1 == std::string::npos || sp2 <= sp1) return true;
  r.method = first.substr(0, sp1);
  std::string target = first.substr(sp1 + 1, sp2 - sp1 - 1);
  size_t pos = le + 2;
  while (pos < he) {
    size_t e = c.in.find("\r\n", pos);
    std::string line = c.in.substr(pos, e - pos);
    size_t colon = line.find(':');
    if (colon != std::string::npos) {
      std::string k = line.substr(0, colon), v = line.substr(colon + 1);
      for (auto& ch : k) ch = (char)tolower((unsigned char)ch);
      while (!v.empty() && v[0] == ' ') v.erase(0, 1);
      r.headers[k] = v;
    }
    pos = e + 2;
  }
  size_t clen = r.headers.count("content-length") ? (size_t)atoi(r.headers["content-length"].c_str()) : 0;
  if (clen > 65536) return true;
  if (c.in.size() < he + 4 + clen) return false;   // Body noch unvollstaendig
  r.body = c.in.substr(he + 4, clen);
  size_t qm = target.find('?');
  r.path = target.substr(0, qm);
  if (qm != std::string::npos) parseParams(target.substr(qm + 1), r.params);
  if (r.headers["content-type"].find("application/x-www-form-urlencoded") != std::string::npos)
    parseParams(r.body, r.params);

  HttpResponse resp;
  // Schutz gegen DNS-Rebinding: nur Anfragen an 127.0.0.1/localhost annehmen
  std::string host = r.headers["host"];
  std::string p = ":" + std::to_string(port_);
  if (host != "127.0.0.1" + p && host != "localhost" + p) {
    resp.status = 403; resp.type = "text/plain"; resp.body = "forbidden";
  } else {
    handler_(r, resp);
  }
  const char* st = resp.status == 200 ? "OK" : resp.status == 403 ? "Forbidden" : resp.status == 404 ? "Not Found" : "Error";
  c.out = "HTTP/1.1 " + std::to_string(resp.status) + " " + st + "\r\nContent-Type: " + resp.type +
          "\r\nContent-Length: " + std::to_string(resp.body.size()) +
          "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n" + resp.body;
  return true;
}

void HttpServer::poll() {
  if (listen_ == kInvalid) return;
  for (;;) {   // neue Verbindungen
    sock_t s = (sock_t)accept(listen_, nullptr, nullptr);
    if (s == kInvalid) break;
    setNonBlocking(s);
    clients_.push_back({s, "", "", 0, false, false, nowMs()});
  }
  uint64_t now = nowMs();
  for (auto& c : clients_) {
    if (c.out.empty()) {
      char buf[4096];
      for (;;) {
        int n = (int)recv(c.s, buf, sizeof buf, 0);
        if (n > 0) { c.in.append(buf, n); continue; }
        if (n == 0 || !wouldBlock()) c.rdClosed = true;
        break;
      }
      if (!c.in.empty() && tryParse(c) && c.out.empty()) c.done = true;
      if (c.out.empty() && c.rdClosed) c.done = true;
    }
    while (!c.out.empty() && c.sent < c.out.size()) {
      int n = (int)send(c.s, c.out.data() + c.sent, (int)(c.out.size() - c.sent), 0);
      if (n > 0) c.sent += n;
      else { if (!wouldBlock()) c.done = true; break; }
    }
    if (!c.out.empty() && c.sent >= c.out.size()) c.done = true;
    if (now - c.t0 > 10000) c.done = true;
  }
  for (size_t i = 0; i < clients_.size();) {
    if (clients_[i].done) { CLOSESOCK(clients_[i].s); clients_.erase(clients_.begin() + i); }
    else i++;
  }
}
