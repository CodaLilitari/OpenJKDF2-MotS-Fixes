#include "jkzone_ws.h"
#include "jkzone_util.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/select.h>
#include <sys/time.h>
#endif

// The system's curl on Linux, the bundled one (src/external/curl, on the
// include path) elsewhere: either way it's curl/curl.h.
#include <curl/curl.h>

namespace jkzone {

static const char* kWsGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
// The lobby closes a socket that sends it more than 64 KiB at once; what it
// sends is no bigger. Anything far past that is a broken stream.
static const size_t kMaxMessage = 16 * 1024 * 1024;

bool ParseWsUrl(const std::string& urlIn, WsUrl& out)
{
    std::string url = urlIn;
    out = WsUrl();
    size_t rest = 0;
    if (url.compare(0, 6, "wss://") == 0) { out.tls = true; rest = 6; }
    else if (url.compare(0, 5, "ws://") == 0) { out.tls = false; rest = 5; }
    else if (url.compare(0, 8, "https://") == 0) { out.tls = true; rest = 8; }
    else if (url.compare(0, 7, "http://") == 0) { out.tls = false; rest = 7; }
    else if (url.find("://") != std::string::npos) return false;
    else { out.tls = true; rest = 0; }

    size_t slash = url.find_first_of("/?", rest);
    std::string hostPort = url.substr(rest, slash == std::string::npos ? std::string::npos : slash - rest);
    if (slash != std::string::npos)
    {
        out.pathAndQuery = url.substr(slash);
        if (out.pathAndQuery[0] == '?')
            out.pathAndQuery = "/" + out.pathAndQuery;
    }
    if (hostPort.empty())
        return false;

    // [v6]:port, host:port or host
    if (hostPort[0] == '[')
    {
        size_t close = hostPort.find(']');
        if (close == std::string::npos)
            return false;
        out.host = hostPort.substr(0, close + 1);
        if (close + 1 < hostPort.size())
        {
            if (hostPort[close + 1] != ':')
                return false;
            out.port = atoi(hostPort.c_str() + close + 2);
        }
    }
    else
    {
        size_t colon = hostPort.rfind(':');
        if (colon != std::string::npos)
        {
            out.host = hostPort.substr(0, colon);
            out.port = atoi(hostPort.c_str() + colon + 1);
        }
        else
        {
            out.host = hostPort;
        }
    }
    if (out.host.empty() || out.port < 0 || out.port > 65535)
        return false;
    if (!out.port)
        out.port = out.tls ? 443 : 80;
    for (char c : out.host)
        if (c <= ' ' || c == '/' || c == '@')
            return false;
    return true;
}

WsClient::WsClient()
    : m_curl(nullptr), m_sock(-1), m_open(false), m_closeCode(0), m_closeSent(false), m_txOff(0), m_msgOp(0)
{
}

WsClient::~WsClient()
{
    Drop();
}

void WsClient::Drop()
{
    if (m_curl)
        curl_easy_cleanup((CURL*)m_curl);
    m_curl = nullptr;
    m_sock = -1;
    m_open = false;
    m_rx.clear();
    m_tx.clear();
    m_txOff = 0;
    m_msg.clear();
    m_msgOp = 0;
}

// select() on the socket for up to ms. 1 ready, 0 not, -1 error.
static int WaitSocket(curl_socket_t sock, bool forWrite, int ms)
{
    fd_set rd, wr, ex;
    FD_ZERO(&rd);
    FD_ZERO(&wr);
    FD_ZERO(&ex);
    if (forWrite)
        FD_SET(sock, &wr);
    else
        FD_SET(sock, &rd);
    FD_SET(sock, &ex);
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    int r = select((int)sock + 1, &rd, &wr, &ex, &tv);
    return r < 0 ? -1 : r > 0 ? 1 : 0;
}

bool WsClient::Open(const std::string& url, int timeoutMs, const char* caBundlePem, const char* userAgent, std::string& err)
{
    Drop();
    m_closeCode = 0;
    m_closeSent = false;

    WsUrl u;
    if (!ParseWsUrl(url, u))
    {
        err = "not a WebSocket address: " + url;
        return false;
    }

    CURL* curl = curl_easy_init();
    if (!curl)
    {
        err = "curl_easy_init failed";
        return false;
    }
    m_curl = curl;

    char portStr[16];
    snprintf(portStr, sizeof(portStr), "%d", u.port);
    std::string curlUrl = std::string(u.tls ? "https://" : "http://") + u.host + ":" + portStr + "/";
    curl_easy_setopt(curl, CURLOPT_URL, curlUrl.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(curl, CURLOPT_CONNECT_ONLY, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, (long)timeoutMs);
    if (u.tls)
    {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(curl, CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
        if (caBundlePem && caBundlePem[0])
        {
            struct curl_blob blob;
            blob.data = (void*)caBundlePem;
            blob.len = strlen(caBundlePem);
            blob.flags = CURL_BLOB_COPY;
            curl_easy_setopt(curl, CURLOPT_CAINFO, NULL);
            curl_easy_setopt(curl, CURLOPT_CAPATH, NULL);
            curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob);
            curl_easy_setopt(curl, CURLOPT_SSLCERTTYPE, "PEM");
        }
    }

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK)
    {
        err = std::string("can't connect to ") + u.host + ":" + portStr + ": " + curl_easy_strerror(res);
        Drop();
        return false;
    }

    curl_socket_t sock = CURL_SOCKET_BAD;
    if (curl_easy_getinfo(curl, CURLINFO_ACTIVESOCKET, &sock) != CURLE_OK || sock == CURL_SOCKET_BAD)
    {
        err = "no socket from curl";
        Drop();
        return false;
    }
    m_sock = (intptr_t)sock;

    // The opening handshake.
    uint8_t keyBytes[16];
    RandomBytes(keyBytes, sizeof(keyBytes));
    std::string key = Base64Encode(keyBytes, sizeof(keyBytes));
    std::string hostHeader = u.host;
    if ((u.tls && u.port != 443) || (!u.tls && u.port != 80))
        hostHeader += std::string(":") + portStr;
    std::string req = "GET " + u.pathAndQuery + " HTTP/1.1\r\n"
                      "Host: " + hostHeader + "\r\n"
                      "Upgrade: websocket\r\n"
                      "Connection: Upgrade\r\n"
                      "Sec-WebSocket-Key: " + key + "\r\n"
                      "Sec-WebSocket-Version: 13\r\n"
                      "User-Agent: " + std::string(userAgent ? userAgent : "OpenJKDF2") + "\r\n"
                      "\r\n";
    m_tx = req;
    m_txOff = 0;

    uint64_t until = NowMs() + (uint64_t)timeoutMs;
    while (Pending())
    {
        if (!Flush(err))
        {
            Drop();
            return false;
        }
        if (!Pending())
            break;
        if (NowMs() >= until)
        {
            err = "timed out sending the WebSocket request";
            Drop();
            return false;
        }
        WaitSocket(sock, true, 20);
    }

    // The response's head, up to the empty line.
    size_t headEnd;
    while ((headEnd = m_rx.find("\r\n\r\n")) == std::string::npos)
    {
        bool gotAny = false;
        if (!ReadSome(err, &gotAny))
        {
            if (err.empty())
                err = "the server closed the connection during the WebSocket handshake";
            Drop();
            return false;
        }
        if (m_rx.size() > 16384)
        {
            err = "the server's answer to the WebSocket request is too long";
            Drop();
            return false;
        }
        if (!gotAny)
        {
            if (NowMs() >= until)
            {
                err = "timed out waiting for the WebSocket handshake";
                Drop();
                return false;
            }
            WaitSocket(sock, false, 20);
        }
    }

    std::string head = m_rx.substr(0, headEnd);
    m_rx.erase(0, headEnd + 4);

    size_t lineEnd = head.find("\r\n");
    std::string status = head.substr(0, lineEnd);
    if (status.compare(0, 9, "HTTP/1.1 ") != 0 || status.compare(9, 3, "101") != 0)
    {
        err = "the server didn't take the WebSocket request (" + status + ")";
        Drop();
        return false;
    }

    // Sec-WebSocket-Accept must be base64(SHA-1(key + GUID)).
    std::string accept;
    size_t pos = lineEnd;
    while (pos != std::string::npos && pos < head.size())
    {
        size_t start = pos + 2;
        size_t end = head.find("\r\n", start);
        std::string line = head.substr(start, end == std::string::npos ? std::string::npos : end - start);
        size_t colon = line.find(':');
        if (colon != std::string::npos)
        {
            std::string name = line.substr(0, colon);
            for (auto& c : name)
                c = (char)tolower((unsigned char)c);
            std::string value = line.substr(colon + 1);
            while (!value.empty() && (value[0] == ' ' || value[0] == '\t'))
                value.erase(0, 1);
            while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
                value.pop_back();
            if (name == "sec-websocket-accept")
                accept = value;
        }
        pos = end;
    }
    std::string expect = key + kWsGuid;
    uint8_t digest[20];
    Sha1(expect.data(), expect.size(), digest);
    if (accept != Base64Encode(digest, sizeof(digest)))
    {
        err = "the server's WebSocket handshake doesn't check out";
        Drop();
        return false;
    }

    m_open = true;
    return true;
}

bool WsClient::Flush(std::string& err)
{
    CURL* curl = (CURL*)m_curl;
    while (m_txOff < m_tx.size())
    {
        size_t sent = 0;
        CURLcode res = curl_easy_send(curl, m_tx.data() + m_txOff, m_tx.size() - m_txOff, &sent);
        if (res == CURLE_AGAIN)
            break;
        if (res != CURLE_OK)
        {
            err = std::string("send failed: ") + curl_easy_strerror(res);
            return false;
        }
        m_txOff += sent;
    }
    if (m_txOff == m_tx.size())
    {
        m_tx.clear();
        m_txOff = 0;
    }
    else if (m_txOff > 65536)
    {
        m_tx.erase(0, m_txOff);
        m_txOff = 0;
    }
    return true;
}

bool WsClient::ReadSome(std::string& err, bool* pGotAny)
{
    CURL* curl = (CURL*)m_curl;
    char buf[16384];
    *pGotAny = false;
    // TLS can hold decrypted bytes the socket no longer shows: read until
    // curl says there's nothing more.
    for (;;)
    {
        size_t n = 0;
        CURLcode res = curl_easy_recv(curl, buf, sizeof(buf), &n);
        if (res == CURLE_AGAIN)
            return true;
        if (res != CURLE_OK)
        {
            err = std::string("receive failed: ") + curl_easy_strerror(res);
            return false;
        }
        if (n == 0)
        {
            err = "the server closed the connection";
            return false;
        }
        m_rx.append(buf, n);
        *pGotAny = true;
        if (m_rx.size() > kMaxMessage + 64)
            return true;
    }
}

bool WsClient::SendFrame(int opcode, const void* pData, size_t len)
{
    if (!m_curl)
        return false;
    uint8_t head[14];
    size_t h = 0;
    head[h++] = (uint8_t)(0x80 | (opcode & 0x0F));
    if (len < 126)
    {
        head[h++] = (uint8_t)(0x80 | len);
    }
    else if (len < 65536)
    {
        head[h++] = 0x80 | 126;
        head[h++] = (uint8_t)(len >> 8);
        head[h++] = (uint8_t)len;
    }
    else
    {
        head[h++] = 0x80 | 127;
        for (int i = 7; i >= 0; i--)
            head[h++] = (uint8_t)((uint64_t)len >> (i * 8));
    }
    uint8_t mask[4];
    RandomBytes(mask, 4);
    memcpy(head + h, mask, 4);
    h += 4;

    size_t at = m_tx.size();
    m_tx.append((const char*)head, h);
    m_tx.append((const char*)pData, len);
    uint8_t* p = (uint8_t*)&m_tx[at + h];
    for (size_t i = 0; i < len; i++)
        p[i] ^= mask[i & 3];

    std::string err;
    if (!Flush(err))
    {
        m_open = false;
        return false;
    }
    return true;
}

bool WsClient::SendText(const std::string& text)
{
    if (!m_open)
        return false;
    return SendFrame(0x1, text.data(), text.size());
}

bool WsClient::SendBinary(const void* pData, size_t len)
{
    if (!m_open)
        return false;
    return SendFrame(0x2, pData, len);
}

bool WsClient::ParseFrames(std::deque<WsFrame>& out, std::string& err)
{
    for (;;)
    {
        size_t n = m_rx.size();
        if (n < 2)
            return true;
        const uint8_t* p = (const uint8_t*)m_rx.data();
        bool fin = (p[0] & 0x80) != 0;
        int opcode = p[0] & 0x0F;
        bool masked = (p[1] & 0x80) != 0;
        uint64_t len = p[1] & 0x7F;
        size_t h = 2;
        if (len == 126)
        {
            if (n < 4)
                return true;
            len = ((uint64_t)p[2] << 8) | p[3];
            h = 4;
        }
        else if (len == 127)
        {
            if (n < 10)
                return true;
            len = 0;
            for (int i = 0; i < 8; i++)
                len = (len << 8) | p[2 + i];
            h = 10;
        }
        if (len > kMaxMessage)
        {
            err = "a message from the server is too big";
            return false;
        }
        uint8_t mask[4] = {0, 0, 0, 0};
        if (masked)
        {
            if (n < h + 4)
                return true;
            memcpy(mask, p + h, 4);
            h += 4;
        }
        if (n < h + len)
            return true;

        std::string payload(m_rx.data() + h, (size_t)len);
        if (masked)
            for (size_t i = 0; i < payload.size(); i++)
                payload[i] ^= (char)mask[i & 3];
        m_rx.erase(0, h + (size_t)len);

        if (opcode == 0x8)
        {
            m_closeCode = payload.size() >= 2 ? (((uint8_t)payload[0] << 8) | (uint8_t)payload[1]) : 1005;
            if (!m_closeSent)
            {
                uint8_t code[2] = {(uint8_t)(m_closeCode >> 8), (uint8_t)m_closeCode};
                SendFrame(0x8, code, 2);
                m_closeSent = true;
            }
            char buf[64];
            snprintf(buf, sizeof(buf), "closed by the server (code %d)", m_closeCode);
            err = buf;
            return false;
        }
        if (opcode == 0x9)
        {
            SendFrame(0xA, payload.data(), payload.size());
            continue;
        }
        if (opcode == 0xA)
            continue;

        if (opcode == 0x1 || opcode == 0x2)
        {
            if (m_msgOp)
            {
                err = "a new message started inside a fragmented one";
                return false;
            }
            if (fin)
            {
                WsFrame f;
                f.opcode = opcode == 0x1 ? WS_TEXT : WS_BINARY;
                f.data.swap(payload);
                out.push_back(std::move(f));
            }
            else
            {
                m_msgOp = opcode;
                m_msg.swap(payload);
            }
        }
        else if (opcode == 0x0)
        {
            if (!m_msgOp)
            {
                err = "a continuation frame with no message to continue";
                return false;
            }
            m_msg += payload;
            if (m_msg.size() > kMaxMessage)
            {
                err = "a fragmented message from the server is too big";
                return false;
            }
            if (fin)
            {
                WsFrame f;
                f.opcode = m_msgOp == 0x1 ? WS_TEXT : WS_BINARY;
                f.data.swap(m_msg);
                m_msg.clear();
                m_msgOp = 0;
                out.push_back(std::move(f));
            }
        }
        else
        {
            err = "an unknown WebSocket opcode from the server";
            return false;
        }
    }
}

bool WsClient::Pump(std::deque<WsFrame>& out, std::string& err)
{
    if (!m_open)
    {
        if (err.empty())
            err = "not connected";
        return false;
    }
    if (!Flush(err))
    {
        m_closeCode = 1006;
        m_open = false;
        return false;
    }
    bool gotAny = false;
    if (!ReadSome(err, &gotAny))
    {
        // What came before the drop still counts.
        std::string parseErr;
        ParseFrames(out, parseErr);
        if (!m_closeCode)
            m_closeCode = 1006;
        m_open = false;
        return false;
    }
    if (!ParseFrames(out, err))
    {
        if (!m_closeCode)
            m_closeCode = 1002;
        m_open = false;
        return false;
    }
    return true;
}

void WaitSocketReadable(intptr_t sockIn, bool alsoWritable, int ms)
{
    if (sockIn < 0)
        return;
    curl_socket_t sock = (curl_socket_t)sockIn;
    fd_set rd, wr;
    FD_ZERO(&rd);
    FD_ZERO(&wr);
    FD_SET(sock, &rd);
    if (alsoWritable)
        FD_SET(sock, &wr);
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    select((int)sock + 1, &rd, &wr, NULL, &tv);
}

void WsClient::Wait(int ms)
{
    if (!m_curl || m_sock < 0)
        return;
    curl_socket_t sock = (curl_socket_t)m_sock;
    fd_set rd, wr;
    FD_ZERO(&rd);
    FD_ZERO(&wr);
    FD_SET(sock, &rd);
    if (Pending())
        FD_SET(sock, &wr);
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    select((int)sock + 1, &rd, &wr, NULL, &tv);
}

void WsClient::Close(int code)
{
    if (m_curl && m_open && !m_closeSent)
    {
        uint8_t c[2] = {(uint8_t)(code >> 8), (uint8_t)code};
        SendFrame(0x8, c, 2);
        m_closeSent = true;
        std::string err;
        // A moment for the close to leave; nothing waits on the answer.
        for (int i = 0; i < 5 && Pending(); i++)
        {
            Wait(10);
            Flush(err);
        }
    }
    Drop();
}

} // namespace jkzone
