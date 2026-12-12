// PixelMon – ESP finden und seriell ansprechen
#include "device.h"
#include <setupapi.h>
#include <cwchar>

// GUID_DEVCLASS_PORTS {4D36E978-E325-11CE-BFC1-08002BE10318}
static const GUID kPortsClass = {0x4D36E978, 0xE325, 0x11CE, {0xBF, 0xC1, 0x08, 0x00, 0x2B, 0xE1, 0x03, 0x18}};

std::vector<PortInfo> listPorts() {
  std::vector<PortInfo> out;
  HDEVINFO set = SetupDiGetClassDevsW(&kPortsClass, nullptr, nullptr, DIGCF_PRESENT);
  if (set == INVALID_HANDLE_VALUE) return out;
  SP_DEVINFO_DATA d{sizeof d};
  for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d); i++) {
    PortInfo p;
    HKEY k = SetupDiOpenDevRegKey(set, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
    if (k != INVALID_HANDLE_VALUE) {
      wchar_t name[64] = L"";
      DWORD sz = sizeof name, type = 0;
      if (RegQueryValueExW(k, L"PortName", nullptr, &type, reinterpret_cast<BYTE*>(name), &sz) == ERROR_SUCCESS)
        p.port = name;
      RegCloseKey(k);
    }
    if (p.port.empty() || wcsncmp(p.port.c_str(), L"COM", 3) != 0) continue;

    wchar_t buf[512] = L"";
    if (SetupDiGetDeviceRegistryPropertyW(set, &d, SPDRP_FRIENDLYNAME, nullptr, reinterpret_cast<BYTE*>(buf), sizeof buf, nullptr))
      p.name = buf;
    else
      p.name = p.port;

    wchar_t hw[1024] = L"";
    if (SetupDiGetDeviceRegistryPropertyW(set, &d, SPDRP_HARDWAREID, nullptr, reinterpret_cast<BYTE*>(hw), sizeof hw - 4, nullptr)) {
      for (wchar_t* s = hw; *s; s += wcslen(s) + 1) {
        std::wstring id(s);
        for (auto& c : id) c = towupper(c);
        if (id.find(L"VID_303A") != std::wstring::npos) p.esp = true;
      }
    }
    out.push_back(p);
  }
  SetupDiDestroyDeviceInfoList(set);
  return out;
}

bool SerialPort::open(const std::wstring& port) {
  close();
  std::wstring path = L"\\\\.\\" + port;
  h_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h_ == INVALID_HANDLE_VALUE) return false;
  port_ = port;

  DCB dcb{sizeof dcb};
  GetCommState(h_, &dcb);
  dcb.BaudRate = 115200;
  dcb.ByteSize = 8;
  dcb.Parity = NOPARITY;
  dcb.StopBits = ONESTOPBIT;
  dcb.fBinary = TRUE;
  dcb.fOutxCtsFlow = FALSE;
  dcb.fOutxDsrFlow = FALSE;
  dcb.fOutX = dcb.fInX = FALSE;
  // DTR und RTS gemeinsam setzen (wie pyserial). RTS allein wuerde den ESP32-C3 resetten.
  dcb.fDtrControl = DTR_CONTROL_ENABLE;
  dcb.fRtsControl = RTS_CONTROL_ENABLE;
  SetCommState(h_, &dcb);

  COMMTIMEOUTS to{};
  to.ReadIntervalTimeout = MAXDWORD;   // ReadFile kehrt sofort zurueck
  to.WriteTotalTimeoutConstant = 500;
  SetCommTimeouts(h_, &to);
  PurgeComm(h_, PURGE_RXCLEAR | PURGE_TXCLEAR);
  return true;
}

void SerialPort::close() {
  if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
  h_ = INVALID_HANDLE_VALUE;
  port_.clear();
}

bool SerialPort::write(const std::string& s) {
  if (!isOpen()) return false;
  DWORD done = 0;
  if (!WriteFile(h_, s.data(), (DWORD)s.size(), &done, nullptr)) return false;
  return done == s.size();
}

std::string SerialPort::readAvailable() {
  std::string out;
  if (!isOpen()) return out;
  char buf[256];
  DWORD got = 0;
  while (ReadFile(h_, buf, sizeof buf, &got, nullptr) && got > 0) out.append(buf, got);
  return out;
}
