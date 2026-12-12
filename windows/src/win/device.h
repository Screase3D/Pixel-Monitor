// PixelMon – ESP finden und seriell ansprechen
#pragma once
#include <windows.h>
#include <string>
#include <vector>

struct PortInfo {
  std::wstring port;      // "COM7"
  std::wstring name;      // Anzeigename
  bool esp = false;       // ESP32-C3/S3 USB-Serial/JTAG (VID 303A)
};

std::vector<PortInfo> listPorts();

class SerialPort {
 public:
  ~SerialPort() { close(); }
  bool open(const std::wstring& port);
  void close();
  bool isOpen() const { return h_ != INVALID_HANDLE_VALUE; }
  bool write(const std::string& s);
  std::string readAvailable();
  const std::wstring& port() const { return port_; }

 private:
  HANDLE h_ = INVALID_HANDLE_VALUE;
  std::wstring port_;
};
