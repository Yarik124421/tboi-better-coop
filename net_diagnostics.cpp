#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <objbase.h>
#include <shellapi.h>
#include <process.h>
#include <share.h>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>

#include "net_diagnostics.h"

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr auto ProbeInterval = 33'333us;
constexpr auto ReplyTimeout = 1500ms;
constexpr size_t OutstandingLimit = 64;
static_assert(OutstandingLimit > ReplyTimeout / ProbeInterval + 1);
constexpr size_t HeaderSize = 32;
using Message = std::array<unsigned char, 64>;
using Key = std::array<unsigned char, 32>;
constexpr char Ping[] = "BCP1PING";
constexpr char Pong[] = "BCP1PONG";

using File = std::unique_ptr<FILE, decltype(&fclose)>;

File OpenFile(const std::wstring& path, const wchar_t* mode) {
    return File(_wfsopen(path.c_str(), mode, _SH_DENYWR), fclose);
}

uint64_t UtcUs() {
    FILETIME now;
    GetSystemTimePreciseAsFileTime(&now);
    return ((uint64_t{now.dwHighDateTime} << 32) | now.dwLowDateTime) / 10 - 11'644'473'600'000'000ULL;
}

uint64_t LoadBigEndian(const unsigned char* data) {
    uint64_t value = 0;
    for (size_t i = 0; i < 8; ++i) {
        value = (value << 8) | data[i];
    }
    return value;
}

void StoreBigEndian(unsigned char* data, uint64_t value) {
    for (size_t i = 8; i != 0; --i) {
        data[i - 1] = static_cast<unsigned char>(value);
        value >>= 8;
    }
}

bool ParseEndpoint(const std::wstring& endpoint, sockaddr_in& address) {
    const auto colon = endpoint.find(L':');
    if (colon == std::wstring::npos || colon == 0 || colon >= INET_ADDRSTRLEN ||
        endpoint.size() <= colon + 1 || endpoint.size() > colon + 6 ||
        endpoint.find_first_not_of(L"0123456789", colon + 1) != std::wstring::npos) {
        return false;
    }
    const auto port = std::wcstoul(endpoint.c_str() + colon + 1, nullptr, 10);
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<u_short>(port));
    if (!port || port > 65535 ||
        InetPtonW(AF_INET, endpoint.substr(0, colon).c_str(), &address.sin_addr) != 1) {
        return false;
    }
    const auto subnet = ntohl(address.sin_addr.s_addr) >> 24;
    return subnet > 0 && subnet < 224;
}

int HexDigit(unsigned char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    ch |= 32;
    return ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
}

bool ReadKey(const std::wstring& path, Key& key) {
    const auto input = OpenFile(path, L"rb");
    if (!input) return false;
    std::array<unsigned char, 80> encoded{};
    const auto size = fread(encoded.data(), 1, encoded.size(), input.get());
    size_t end = size;
    while (end && (encoded[end - 1] == '\r' || encoded[end - 1] == '\n' ||
                   encoded[end - 1] == ' ' || encoded[end - 1] == '\t')) {
        --end;
    }
    bool valid = end == key.size() * 2 && size < encoded.size() && !ferror(input.get());
    for (size_t i = 0; valid && i < key.size(); ++i) {
        const int high = HexDigit(encoded[2 * i]);
        const int low = HexDigit(encoded[2 * i + 1]);
        valid = high >= 0 && low >= 0;
        key[i] = static_cast<unsigned char>((high * 16) + low);
    }
    SecureZeroMemory(encoded.data(), encoded.size());
    return valid;
}

struct Connection {
    Key key{};
    BCRYPT_ALG_HANDLE hmac = nullptr;
    SOCKET socket = INVALID_SOCKET;
    bool winsock = false;

    ~Connection() {
        SecureZeroMemory(key.data(), key.size());
        if (hmac) BCryptCloseAlgorithmProvider(hmac, 0);
        if (socket != INVALID_SOCKET) closesocket(socket);
        if (winsock) WSACleanup();
    }

    bool Sign(Message& data) {
        return BCryptHash(hmac, key.data(), static_cast<ULONG>(key.size()), data.data(),
                          HeaderSize, data.data() + HeaderSize, 32) == 0;
    }

    bool Verify(const Message& data) {
        Message expected = data;
        if (!Sign(expected)) return false;
        unsigned difference = 0;
        for (size_t i = HeaderSize; i < data.size(); ++i) {
            difference |= data[i] ^ expected[i];
        }
        return difference == 0;
    }
};

struct Outstanding {
    uint64_t sequence = 0;
    Clock::time_point sent{};
};

struct Probe {
    std::wstring file;
    std::wstring keyFile;
    std::wstring destination;
    uint64_t session = 0;
    FILE* log = nullptr;

    void Event(const char* event, uint64_t sequence = 0, int64_t rttUs = -1,
               uint64_t serverUs = 0, int error = 0) const {
        fprintf(log, "%llu\t%s\t%016llx\t%llu\t%lld\t%llu\t%d\n",
                UtcUs(), event, session, sequence, rttUs, serverUs, error);
        fflush(log);
    }

    void Run() {
        const auto output = OpenFile(file, L"wb");
        if (!output) return;
        log = output.get();
        fputs("utc_us\tevent\tsession\tsequence\trtt_us\tserver_utc_us\terror\n", log);

        Connection connection;
        if (!ReadKey(keyFile, connection.key)) {
            Event("invalid_or_missing_key");
            return;
        }
        if (BCryptOpenAlgorithmProvider(&connection.hmac, BCRYPT_SHA256_ALGORITHM, nullptr,
                                        BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0 ||
            BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&session), sizeof(session),
                            BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
            Event("crypto_error");
            return;
        }
        WSADATA data{};
        const int startup = WSAStartup(MAKEWORD(2, 2), &data);
        if (startup != 0) {
            Event("winsock_error", 0, -1, 0, startup);
            return;
        }
        connection.winsock = true;
        sockaddr_in address{};
        if (!ParseEndpoint(destination, address)) {
            Event("invalid_endpoint");
            return;
        }
        connection.socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (connection.socket == INVALID_SOCKET ||
            connect(connection.socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR) {
            Event("socket_error", 0, -1, 0, WSAGetLastError());
            return;
        }
        u_long nonBlocking = 1;
        if (ioctlsocket(connection.socket, FIONBIO, &nonBlocking) == SOCKET_ERROR) {
            Event("socket_error", 0, -1, 0, WSAGetLastError());
            return;
        }
        Event("probe_started");

        std::array<Outstanding, OutstandingLimit> waiting{};
        uint64_t sequence = 0;
        auto nextSend = Clock::now();
        while (!ferror(log)) {
            auto now = Clock::now();
            for (auto& item : waiting) {
                if (item.sequence && now - item.sent >= ReplyTimeout) {
                    Event("timeout", item.sequence);
                    item.sequence = 0;
                }
            }
            if (now >= nextSend) {
                nextSend += ProbeInterval;
                if (nextSend <= now) nextSend = now + ProbeInterval;
                ++sequence;
                Message packet{};
                memcpy(packet.data(), Ping, 8);
                StoreBigEndian(packet.data() + 8, session);
                StoreBigEndian(packet.data() + 16, sequence);
                StoreBigEndian(packet.data() + 24, UtcUs());
                if (!connection.Sign(packet)) {
                    Event("crypto_error", sequence);
                    return;
                }
                const auto sentAt = Clock::now();
                const int result = send(connection.socket, reinterpret_cast<const char*>(packet.data()),
                                        static_cast<int>(packet.size()), 0);
                if (result == static_cast<int>(packet.size())) {
                    waiting[sequence % waiting.size()] = {sequence, sentAt};
                    Event("sent", sequence);
                } else {
                    Event("send_error", sequence, -1, 0, WSAGetLastError());
                }
            }

            auto sleepUs = std::chrono::duration_cast<std::chrono::microseconds>(nextSend - Clock::now()).count();
            if (sleepUs < 0) sleepUs = 0;
            timeval timeout{0, static_cast<long>(sleepUs)};
            fd_set ready;
            FD_ZERO(&ready);
            FD_SET(connection.socket, &ready);
            const int received = select(0, &ready, nullptr, nullptr, &timeout);
            if (received == SOCKET_ERROR) {
                Event("socket_error", 0, -1, 0, WSAGetLastError());
                return;
            }
            if (!received) continue;

            Message reply{};
            const int size = recv(connection.socket, reinterpret_cast<char*>(reply.data()),
                                  static_cast<int>(reply.size()), 0);
            now = Clock::now();
            if (size == SOCKET_ERROR) {
                const int error = WSAGetLastError();
                if (error != WSAEWOULDBLOCK && error != WSAEMSGSIZE) {
                    Event("receive_error", 0, -1, 0, error);
                }
                continue;
            }
            if (size != static_cast<int>(reply.size()) || memcmp(reply.data(), Pong, 8) != 0 ||
                LoadBigEndian(reply.data() + 8) != session) continue;
            const auto id = LoadBigEndian(reply.data() + 16);
            auto& item = waiting[id % waiting.size()];
            if (!id || item.sequence != id || !connection.Verify(reply)) continue;
            const auto rtt = std::chrono::duration_cast<std::chrono::microseconds>(now - item.sent).count();
            Event("reply", id, rtt, LoadBigEndian(reply.data() + 24));
            item.sequence = 0;
        }
    }
};

struct Capture {
    std::wstring script;
    std::wstring directory;
    HANDLE online;

    void Run() const {
        const auto statusPath = directory + L"\\wire-launch.txt";
        auto status = [&](const char* message, DWORD error = 0) {
            const auto file = OpenFile(statusPath, L"ab");
            if (file) fprintf(file.get(), "%llu\t%s\t%lu\n", UtcUs(), message, error);
        };
        if (!online) {
            status("event_unavailable");
            return;
        }
        if (GetFileAttributesW(script.c_str()) == INVALID_FILE_ATTRIBUTES) {
            status("missing_capture_script", GetLastError());
            return;
        }
        status("waiting_for_online_run");
        if (WaitForSingleObject(online, INFINITE) != WAIT_OBJECT_0) {
            status("wait_failed", GetLastError());
            return;
        }
        wchar_t systemPath[MAX_PATH];
        const UINT len = GetSystemDirectoryW(systemPath, _countof(systemPath));
        if (!len || len >= _countof(systemPath)) {
            status("system_directory_error", GetLastError());
            return;
        }
        const std::wstring powershell = std::wstring(systemPath) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
        const std::wstring arguments = L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + script +
            L"\" -GamePid " + std::to_wstring(GetCurrentProcessId()) + L" -TraceDirectory \"" + directory + L"\"";
        // ShellExecute invokes Windows consent on this worker, outside the game's update thread.
        const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        SHELLEXECUTEINFOW launch{};
        launch.cbSize = sizeof(launch);
        launch.fMask = SEE_MASK_NOASYNC;
        launch.lpVerb = L"runas";
        launch.lpFile = powershell.c_str();
        launch.lpParameters = arguments.c_str();
        launch.nShow = SW_HIDE;
        if (ShellExecuteExW(&launch)) {
            status("capture_helper_started");
        } else {
            status("capture_helper_failed", GetLastError());
        }
        if (SUCCEEDED(com)) CoUninitialize();
    }
};

template <typename Task>
unsigned __stdcall RunWorker(void* argument) {
    std::unique_ptr<Task> task(static_cast<Task*>(argument));
    task->Run();
    return 0;
}

template <typename Task>
void StartWorker(Task* task, const std::wstring& directory, const wchar_t* errorName) {
    const auto worker = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, RunWorker<Task>, task, 0, nullptr));
    if (worker) {
        CloseHandle(worker);
        return;
    }
    delete task;
    const std::wstring path = directory + L"\\" + errorName;
    const auto file = OpenFile(path, L"ab");
    if (file) fputs("worker_start_failed\n", file.get());
}

}

void StartNetworkDiagnostics(const wchar_t* gameFile, const wchar_t* traceDirectory,
                             bool wireTrace, HANDLE online, const std::wstring& udpProbe) {
    if (!wireTrace && udpProbe.empty()) return;
    const std::wstring game(gameFile);
    const auto assets = game.substr(0, game.find_last_of(L'\\')) + L"\\BetterCoop\\diagnostics\\";
    const std::wstring directory(traceDirectory);
    if (!udpProbe.empty()) {
        StartWorker(new Probe{directory + L"\\udp-probe.tsv", assets + L"probe-key.txt", udpProbe},
                    directory, L"udp-probe-error.txt");
    }
    if (wireTrace) {
        StartWorker(new Capture{assets + L"Start-WireTrace.ps1", directory, online},
                    directory, L"wire-launch.txt");
    }
}
