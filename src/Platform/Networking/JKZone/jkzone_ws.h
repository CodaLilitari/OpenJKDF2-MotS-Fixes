#ifndef _PLATFORM_NETWORKING_JKZONE_WS_H
#define _PLATFORM_NETWORKING_JKZONE_WS_H

// A WebSocket client (RFC 6455) on libcurl's CONNECT_ONLY stream, which gives
// a plain or TLS connection with the curl the game already links. The lobby
// at jediknight.zone (jkdf2mp-bb-server) speaks text lines and binary game
// packets over one of these.
//
// Not thread-safe: the network thread (jkzone_net.cpp) holds a lock around
// every call.

#include <stddef.h>
#include <stdint.h>
#include <deque>
#include <string>

namespace jkzone {

enum
{
    WS_TEXT = 1,
    WS_BINARY = 2,
};

struct WsFrame
{
    int opcode;        // WS_TEXT or WS_BINARY
    std::string data;
};

struct WsUrl
{
    bool tls = false;
    std::string host;
    int port = 0;
    std::string pathAndQuery = "/";
};

// ws://host[:port][/path][?query], wss://..., or a bare host[:port][/path],
// which is taken as wss://. false for anything else.
bool ParseWsUrl(const std::string& url, WsUrl& out);

// Waits up to ms for sock to be readable (or writable too, with forWrite).
void WaitSocketReadable(intptr_t sock, bool alsoWritable, int ms);

class WsClient
{
public:
    WsClient();
    ~WsClient();

    // Connects and does the opening handshake, waiting at most timeoutMs.
    // caBundlePem: the CA certificates to trust for wss://, NULL for the
    // system's. userAgent goes in the request.
    bool Open(const std::string& url, int timeoutMs, const char* caBundlePem, const char* userAgent, std::string& err);
    bool IsOpen() const { return m_open; }

    // Reads whatever has come, without waiting, and appends each whole text or
    // binary message to out. Answers pings. false once the connection is
    // closed or broken (err says how; closeCode is the peer's close code, or
    // 1006 for a connection that just dropped).
    bool Pump(std::deque<WsFrame>& out, std::string& err);
    int CloseCode() const { return m_closeCode; }

    // Queues a message and writes as much as the socket takes now. The rest
    // goes out on later calls to Pump or Send.
    bool SendText(const std::string& text);
    bool SendBinary(const void* pData, size_t len);

    // Bytes queued but not yet handed to the socket.
    size_t Pending() const { return m_tx.size() - m_txOff; }

    // Waits up to ms for something to read (or room to write, with bytes
    // pending).
    void Wait(int ms);
    // The socket, for waiting on it outside the lock (WaitSocket); -1 if
    // there's none.
    intptr_t Socket() const { return m_curl ? m_sock : -1; }

    // Sends a close frame (best effort) and drops the connection.
    void Close(int code = 1000);

private:
    bool SendFrame(int opcode, const void* pData, size_t len);
    bool Flush(std::string& err);
    bool ReadSome(std::string& err, bool* pGotAny);
    bool ParseFrames(std::deque<WsFrame>& out, std::string& err);
    void Drop();

    void* m_curl;        // CURL*
    intptr_t m_sock;     // curl_socket_t
    bool m_open;
    int m_closeCode;
    bool m_closeSent;

    std::string m_rx;    // bytes read, not yet parsed
    std::string m_tx;    // bytes to write
    size_t m_txOff;

    std::string m_msg;   // a fragmented message being put together
    int m_msgOp;
};

} // namespace jkzone

#endif // _PLATFORM_NETWORKING_JKZONE_WS_H
